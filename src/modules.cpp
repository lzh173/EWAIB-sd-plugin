// SPDX-License-Identifier: GPL-3.0-only
#include "modules.h"
#include "iq_source.h"
#include "lora_decoder.h"
#include "lora_business.h"
#include "decode_executor.h"
#include "live_iq_queue.h"
#include <chrono>
#include "imgui/imgui.h"
#include "logger.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace ewaib {
Module::Module(std::string i,std::string o,nlohmann::json p,int s):ProcessingModule(i,o,p),stage(s) {}
std::vector<ModuleDataType> Module::getInputTypes(){return stage==0?std::vector<ModuleDataType>{DATA_FILE,DATA_DSP_STREAM}:std::vector<ModuleDataType>{DATA_FILE,DATA_STREAM};}
std::vector<ModuleDataType> Module::getOutputTypes(){return stage==2?std::vector<ModuleDataType>{DATA_FILE}:std::vector<ModuleDataType>{DATA_FILE,DATA_STREAM};}
void Module::stop(){stopped=true;if(input_stream){input_stream->stopReader();input_stream->stopWriter();}if(input_fifo){input_fifo->stopReader();input_fifo->stopWriter();}if(output_fifo){output_fifo->stopReader();output_fifo->stopWriter();}}
void Module::drawUI(bool window){
    static constexpr const char* titles[]={"FY-4 EWAIB LoRa Demodulator","FY-4 EWAIB SW Decoder","FY-4 EWAIB File Assembler"};
    if(ImGui::Begin(titles[stage],NULL,window ? 0 : NOWINDOW_FLAGS)) {
        const auto now = std::chrono::steady_clock::now();
        if (now - rendered_at >= std::chrono::milliseconds(200)) {
            rendered_snapshot = ui.snapshot();
            rendered_at = now;
        }
        drawModuleUI(rendered_snapshot);
    }
    ImGui::End();
}
void Module::publish_stats(){
    // SatDump 1.2.2 copies public module_stats without a mutex. Do not mutate
    // that JSON from processing threads. Consumers use status_snapshot(), the
    // same synchronized evidence snapshot used by the UI.
    // State is sampled on the UI thread (at most 5 Hz) or by explicit callers.
}
void Module::process(){
    std::error_code ec;const auto size=input_data_type==DATA_FILE?std::filesystem::file_size(d_input_file,ec):0;
    ui.reset(stage,input_data_type!=DATA_FILE,ec?0:size);
    try{if(stage==0)run_lora();else run_records();ui.finish(stopped?UiStatus::Stopped:UiStatus::Unknown,stopped?"Cancelled":"Input complete; see validation evidence below");publish_stats();}
    catch(const std::exception& e){const bool cancelled=stopped.load();if(!cancelled){logger->error("%s: %s",getIDM().c_str(),e.what());ui.addDiagnostic(e.what(),UiStatus::Failed);}ui.finish(cancelled?UiStatus::Stopped:UiStatus::Failed,cancelled?"Cancelled":e.what());stop();publish_stats();if(input_data_type==DATA_FILE&&output_data_type==DATA_FILE&&!cancelled)throw;}
}
namespace {
void emit(ProcessingModule* /*unused*/,const Record& r,std::ofstream& f,const std::shared_ptr<dsp::RingBuffer<std::uint8_t>>& fifo,bool streaming){
    auto b=encode(r);if(streaming){if(!fifo||fifo->write(b.data(),static_cast<int>(b.size()))<0)throw std::runtime_error("record output stopped");}
    if(!streaming||f.is_open()){f.write(reinterpret_cast<const char*>(b.data()),b.size());if(!f)throw std::runtime_error("record output write failed");}
}
}
void Module::run_lora(){
    const double fs=d_parameters.at("samplerate").get<double>();
    lora::Config cfg;cfg.sf=d_parameters.value("sf",9);cfg.bandwidth_hz=d_parameters.value("bandwidth",812500.0);cfg.cfo_hz=d_parameters.value("cfo_hz",0.0);
    if(cfg.sf<7||cfg.sf>12||!std::isfinite(fs)||!std::isfinite(cfg.bandwidth_hz)||!std::isfinite(cfg.cfo_hz)||fs<cfg.bandwidth_hz||cfg.bandwidth_hz<=0||fs>20000000)throw std::invalid_argument("invalid LoRa parameters (fs <=20Msps required)");
    const auto iq=d_parameters.value("iq_inverted",std::string("both"));
    if(iq=="both")cfg.iq_mode=lora::IqMode::Both;else if(iq=="normal")cfg.iq_mode=lora::IqMode::Normal;else if(iq=="inverted")cfg.iq_mode=lora::IqMode::Inverted;else throw std::invalid_argument("iq_inverted must be normal/inverted/both");
    const auto ld=d_parameters.value("ldro",std::string("both"));
    if(ld=="both")cfg.ldro_mode=lora::LdroMode::Both;else if(ld=="auto")cfg.ldro_mode=lora::LdroMode::Auto;else if(ld=="enabled")cfg.ldro_mode=lora::LdroMode::Enabled;else if(ld=="disabled")cfg.ldro_mode=lora::LdroMode::Disabled;else throw std::invalid_argument("invalid ldro");
    const double epoch=d_parameters.value("start_timestamp",0.0);
    if(!std::isfinite(epoch)||epoch<0||epoch>18000000000.0)throw std::invalid_argument("invalid start_timestamp");
    const double symbol=std::ldexp(1.0,cfg.sf)/cfg.bandwidth_hz;
    // CR4/8, 255 bytes, LDRO enabled is the longest supported explicit packet.
    const double packet_symbols=32+8+std::ceil((8*255.0-4*cfg.sf+28+16)/(4*(cfg.sf-2)))*8;
    const std::size_t overlap=static_cast<std::size_t>(std::ceil(packet_symbols*symbol*fs));
    const std::size_t advance=static_cast<std::size_t>(std::ceil(fs));
    const std::size_t window=overlap+advance;
    if(window>16000000)throw std::invalid_argument("LoRa window exceeds 16M samples; reduce samplerate");
    const bool streaming=input_data_type==DATA_DSP_STREAM;
    std::unique_ptr<IQSource> source;if(!streaming)source=std::make_unique<IQSource>(d_input_file,d_parameters.value("baseband_format",std::string("cf32")));
    if(streaming&&!input_stream)throw std::runtime_error("missing DSP input");
    std::ofstream out;if(output_data_type==DATA_FILE||d_parameters.value("save_lora_records",false)){out.open(d_output_file_hint+".lora.ewr",std::ios::binary);if(!out)throw std::runtime_error("cannot open LoRa output");d_output_files.push_back(d_output_file_hint+".lora.ewr");}
    std::vector<std::complex<float>> buffer;buffer.reserve(window+1048576);std::uint64_t base=0,processed=0;std::atomic<std::uint64_t> discarded_window_samples{0};
    std::deque<std::pair<std::uint64_t,std::vector<std::uint8_t>>> recent;
    const int requested_workers=d_parameters.value("decoder_threads",static_cast<int>(std::min(4u,std::max(1u,std::thread::hardware_concurrency()/2))));
    if(requested_workers<1||requested_workers>16)throw std::invalid_argument("decoder_threads must be 1..16");
    DecodeExecutor executor(requested_workers>1?requested_workers:0);
    ui.update([&](UiSnapshot& s){s.sample_rate=fs;s.workers=requested_workers;s.fft_backend=lora::fft_backend_name();s.configuration="SF"+std::to_string(cfg.sf)+" / BW "+std::to_string(cfg.bandwidth_hz)+" Hz / IQ "+iq+" / LDRO "+ld;});
    auto decode=[&](std::size_t range){
        const auto scan=std::min(buffer.size(),range+static_cast<std::size_t>(std::ceil(24*symbol*fs)));
        const auto search_start=std::chrono::steady_clock::now();
        const auto candidates=lora::detect_candidates(buffer,fs,cfg,scan);
        const auto decode_start=std::chrono::steady_clock::now();
        ui.update([&](UiSnapshot& s){s.search_seconds+=std::chrono::duration<double>(decode_start-search_start).count();s.counters.candidates+=std::count_if(candidates.begin(),candidates.end(),[&](const auto& c){return c.sample_offset<range;});s.queued=static_cast<unsigned>(candidates.size());});
        std::vector<lora::Packet> packets;
        // A bounded batch keeps IQ borrowed until all jobs finish, including
        // exceptional exits. Each thread retains its own FFT/cache workspace.
        for(std::size_t start=0;start<candidates.size()&&!stopped;){
            std::vector<std::future<std::vector<lora::Packet>>> pending;
            while(start<candidates.size()&&pending.size()<static_cast<std::size_t>(requested_workers)){
                const auto c=candidates[start++];if(c.sample_offset>=range)continue;
                if(requested_workers==1){auto decoded=lora::decode_window(buffer,fs,cfg,&c);for(auto& p:decoded)if(p.sample_offset<range)packets.push_back(std::move(p));break;}
                pending.push_back(executor.submit([&,c]{if(stopped)return std::vector<lora::Packet>{};return lora::decode_window(buffer,fs,cfg,&c);}));
            }
            std::exception_ptr error;
            for(auto& result:pending){try{auto decoded=result.get();for(auto& p:decoded)if(p.sample_offset<range)packets.push_back(std::move(p));}catch(...){if(!error)error=std::current_exception();}}
            if(error)std::rethrow_exception(error);
        }
        ui.update([&](UiSnapshot& s){s.decode_seconds+=std::chrono::duration<double>(std::chrono::steady_clock::now()-decode_start).count();s.queued=0;s.counters.crc_valid_packets+=packets.size();});
        std::stable_sort(packets.begin(),packets.end(),[](const auto& a,const auto& b){return a.sample_offset<b.sample_offset;});
        for(const auto& p:packets){
                const auto offset=base+p.sample_offset;
                while(!recent.empty()&&recent.front().first+window<offset)recent.pop_front();
                bool dup=false;for(const auto& old:recent)if(std::abs(double(old.first)-double(offset))<fs*.02&&old.second==p.payload){dup=true;break;}
                if(dup){ui.update([](UiSnapshot& s){++s.counters.duplicates;});continue;}
                if(recent.size()>=4096)recent.pop_front();
                recent.push_back({offset,p.payload});
                const long double ns=(static_cast<long double>(epoch)+static_cast<long double>(offset)/fs)*1000000000.L;
                if(ns>std::numeric_limits<std::uint64_t>::max())throw std::runtime_error("timestamp overflow");
                Record r;r.flags=CrcKnown|CrcValid|(epoch>0?AbsoluteTime:0);r.sample_offset=offset;r.timestamp_ns=static_cast<std::uint64_t>(ns);r.payload=p.payload;
                emit(this,r,out,output_fifo,output_data_type==DATA_STREAM);++accepted;
                ui.update([&](UiSnapshot& s){s.counters.accepted=accepted;s.last_snr=p.snr_db;s.last_cfo=p.cfo_hz;s.has_snr=true;s.has_cfo=true;});
        }
        const auto duration=std::chrono::duration<double>(std::chrono::steady_clock::now()-search_start).count();
        processed+=range;ui.update([&](UiSnapshot& s){s.processed_samples=processed;s.last_decode_seconds=duration;s.last_input_seconds=range/fs;});
        ui.setStage(0,packets.empty()?UiStatus::Receiving:UiStatus::Verified,packets.empty()?"Searching preambles":"Payload CRC verified");publish_stats();
    };
    const double queue_seconds=d_parameters.value("live_buffer_seconds",4.0);
    if(!std::isfinite(queue_seconds)||queue_seconds<1||queue_seconds>30)throw std::invalid_argument("live_buffer_seconds must be 1..30");
    const auto queue_capacity=std::min<std::size_t>(32000000,static_cast<std::size_t>(std::ceil(fs*queue_seconds)));
    LiveIqQueue queue(queue_capacity);
    std::thread receiver;std::exception_ptr receiver_error;
    struct ReceiverGuard{std::function<void()> cleanup;~ReceiverGuard(){cleanup();}} guard{[&]{queue.close();if(receiver.joinable()){input_stream->stopReader();receiver.join();}}};
    if(streaming)receiver=std::thread([&]{
        std::uint64_t acquired=0;
        auto published=std::chrono::steady_clock::now()-std::chrono::seconds(1);
        auto publish_capture=[&]{
            const auto stats=queue.snapshot();
            ui.update([&](UiSnapshot& s){s.counters.input_samples=acquired;s.counters.input_bytes=acquired*sizeof(std::complex<float>);s.counters.dropped_samples=stats.dropped_samples+discarded_window_samples.load();s.counters.overruns=stats.overruns;s.live_queue_samples=stats.queued_samples;s.live_queue_capacity=stats.capacity_samples;s.live_backlog_seconds=stats.queued_samples/fs;});
            published=std::chrono::steady_clock::now();
        };
        try{while(!stopped){const int n=input_stream->read();if(n<=0)break;
            auto block=queue.acquire(static_cast<std::size_t>(n));
            for(int i=0;i<n;++i)block[i]={input_stream->readBuf[i].real,input_stream->readBuf[i].imag};
            input_stream->flush();const auto offset=acquired;acquired+=block.size();
            if(!queue.push(std::move(block),offset))break;
            if(std::chrono::steady_clock::now()-published>=std::chrono::milliseconds(200))publish_capture();
        }publish_capture();}catch(...){receiver_error=std::current_exception();}queue.close();
    });
    std::uint64_t next_sample=0;
    while(!stopped){
        std::vector<std::complex<float>> block;
        if(streaming){LiveIqQueue::Block incoming;if(!queue.pop(incoming))break;
            if(incoming.absolute_sample_offset!=next_sample){discarded_window_samples+=buffer.size();buffer.clear();recent.clear();base=incoming.absolute_sample_offset;emit(this,Record{Kind::Gap,0,0,base,{}},out,output_fifo,output_data_type==DATA_STREAM);ui.addDiagnostic("Input overrun: sample gap; partial IQ window discarded",UiStatus::Failed);}
            next_sample=incoming.absolute_sample_offset+incoming.samples.size();block=std::move(incoming.samples);
        }
        else block=source->read(std::min<std::size_t>(1048576,window-buffer.size()));
        if(block.empty())break;
        if(!streaming)ui.update([&](UiSnapshot& s){s.counters.input_samples+=block.size();const auto format=d_parameters.value("baseband_format",std::string("cf32"));s.counters.input_bytes+=block.size()*(format=="cf32"?8:format=="cs16"?4:2);});
        buffer.insert(buffer.end(),block.begin(),block.end());
        if(streaming)queue.recycle(std::move(block));
        while(buffer.size()>=window&&!stopped){
            // Decode several overlapping advances before compacting. The prior
            // one-step erase moved up to the full multi-megabyte IQ window on
            // every pass, which is costly on mobile CPUs.
            const auto available = buffer.size() - window + advance;
            const auto batch = std::min<std::size_t>(advance * 4, available);
            decode(batch);
            buffer.erase(buffer.begin(), buffer.begin() + batch);
            base += batch;
        }
    }
    if(receiver.joinable()){if(stopped)input_stream->stopReader();receiver.join();}
    if(receiver_error)std::rethrow_exception(receiver_error);
    if(!stopped&&!buffer.empty())decode(buffer.size());
    if(!stopped)emit(this,Record{Kind::End,0,0,0,{}},out,output_fifo,output_data_type==DATA_STREAM);
}
void Module::run_records(){
    std::ifstream in;if(input_data_type==DATA_FILE){in.open(d_input_file,std::ios::binary);if(!in)throw std::runtime_error("cannot open records input");}
    Read read=[&](std::uint8_t* p,std::size_t n)->std::size_t{if(input_data_type==DATA_STREAM){if(!input_fifo)throw std::runtime_error("missing FIFO");const int got=input_fifo->read(p,static_cast<int>(n));if(got<0){stop();return 0;}return got;}in.read(reinterpret_cast<char*>(p),n);if(in.bad())throw std::runtime_error("record input I/O failure");return static_cast<std::size_t>(in.gcount());};
    std::ofstream out;
    if(stage==1&&(output_data_type==DATA_FILE||d_parameters.value("save_sw_records",false))){out.open(d_output_file_hint+".sw.ewr",std::ios::binary);if(!out)throw std::runtime_error("cannot open SW output");d_output_files.push_back(d_output_file_hint+".sw.ewr");}
    lora::Assembler assembler;
    if(stage==2){if(output_data_type!=DATA_FILE)throw std::invalid_argument("assembler only outputs files");std::filesystem::create_directories(d_output_file_hint+"_files");assembler.set_output_directory(std::filesystem::path(d_output_file_hint+"_files"));}
    auto last_summary=std::chrono::steady_clock::now()-std::chrono::seconds(1);
    auto refresh_products=[&]{
        const auto summary=assembler.snapshot_summary();
        ui.update([&](UiSnapshot& s){s.counters.crc_completed_files=summary.total_crc_valid;});
        for(const auto& f:summary.completed){ProductSummary p;p.id=f.id;p.name=f.name;p.bytes=f.bytes;p.segments=f.segment_count;p.expected_segments=f.segment_count;p.receptions=f.receptions;p.crc_valid=f.crc_valid;p.integrity=f.integrity;p.detail=f.status;p.status=f.crc_valid&&f.integrity?UiStatus::Verified:UiStatus::Failed;if(f.product){p.product=f.product->product;p.source=f.product->source;p.timestamp=f.product->timestamp_bcd;}ui.upsertProduct(std::move(p));}
        for(const auto& f:summary.in_progress){ProductSummary p;p.id=f.id;p.name=f.name;p.bytes=f.received_bytes;p.segments=static_cast<std::uint32_t>(f.received_segments);p.expected_segments=f.expected_segments;p.detail=f.status;p.status=f.status.rfind("waiting_",0)==0?UiStatus::Receiving:UiStatus::Failed;ui.upsertProduct(std::move(p));}
        for(const auto& note:assembler.diagnostics())ui.addDiagnostic(note,UiStatus::Unknown);
        assembler.clear_diagnostics();
        last_summary=std::chrono::steady_clock::now();
    };
    Record r;bool ended=false;
    while(!stopped&&read_record(read,r)){
        ui.update([&](UiSnapshot& s){++s.counters.input_records;s.counters.input_bytes+=header_size+r.payload.size();});
        if(r.kind==Kind::End){ended=true;break;}
        if(r.kind==Kind::Gap){if(stage==1)emit(this,r,out,output_fifo,output_data_type==DATA_STREAM);else assembler.reset_continuity();ui.addDiagnostic("Input sample gap: prefix continuity reset",UiStatus::Failed);continue;}
        Record sw;
        if(stage==1){if(!decode_sw(r,sw)){++rejected;ui.update([&](UiSnapshot& s){s.counters.rejected=rejected;});continue;}emit(this,sw,out,output_fifo,output_data_type==DATA_STREAM);++accepted;}
        else {if(r.kind!=Kind::SW)throw std::runtime_error("assembler expected SW record");Record raw=r;raw.kind=Kind::LoRa;if(!decode_sw(raw,sw)||sw.flags!=r.flags){++rejected;ui.update([&](UiSnapshot& s){s.counters.rejected=rejected;});continue;}assembler.ingest(r.payload,r.timestamp_ns/1e9);++accepted;}
        const auto type=sw.payload[(sw.flags&Prefixed)?3:2];
        ui.update([&](UiSnapshot& s){s.counters.accepted=accepted;++s.counters.sw_types[type];});
        ui.setStage(stage,stage==1?UiStatus::Verified:UiStatus::Receiving,stage==1?"SW structure verified":"Receiving file segments");
        if(std::chrono::steady_clock::now()-last_summary>=std::chrono::milliseconds(500)){if(stage==2)refresh_products();else last_summary=std::chrono::steady_clock::now();publish_stats();}
    }
    if(!stopped&&!ended)throw std::runtime_error("missing End record (unclean stream)");
    if(stage==1&&!stopped)emit(this,Record{Kind::End,0,0,0,{}},out,output_fifo,output_data_type==DATA_STREAM);
    if(stage==2){
        refresh_products();
        const auto summary=assembler.snapshot_summary();ui.setStage(2,summary.total_crc_valid?UiStatus::Verified:UiStatus::Unknown,summary.total_crc_valid?"CRC verified files available":"No complete CRC verified file yet");
        // Core may suffix colliding names and also writes PNG sidecars.
        for(const auto& entry:std::filesystem::directory_iterator(assembler.output_directory()))
            if(entry.is_regular_file())d_output_files.push_back(entry.path().string());
        for(const auto& note:assembler.diagnostics())logger->warn("SW: %s",note.c_str());
    }
}
}
