// Independent integration harness: real SatDump 1.2.2 headers, minimal host stubs.
#include "modules.h"
#include "logger.h"
#include "imgui/imgui.h"
#include <future>
#include <fstream>
#include <iostream>
#include <filesystem>
#include <chrono>
ProcessingModule::ProcessingModule(std::string i,std::string o,nlohmann::json p):d_input_file(i),d_output_file_hint(o),d_parameters(p){input_active=false;streamingInput=false;}
void ProcessingModule::setInputType(ModuleDataType t){input_data_type=t;streamingInput=t!=DATA_FILE;}
void ProcessingModule::setOutputType(ModuleDataType t){output_data_type=t;}
ModuleDataType ProcessingModule::getInputType(){return input_data_type;}
ModuleDataType ProcessingModule::getOutputType(){return output_data_type;}
std::vector<std::string> ProcessingModule::getOutputs(){return d_output_files;}
void ProcessingModule::init(){}
void ProcessingModule::stop(){}
std::shared_ptr<slog::Logger> logger=std::make_shared<slog::Logger>();
void slog::Logger::logf(slog::LogLevel,std::string fmt,va_list args){vfprintf(stderr,fmt.c_str(),args);fputc('\n',stderr);}
namespace dsp { int STREAM_BUFFER_SIZE=8192; int RING_BUF_SZ=65536; }
namespace ImGui { bool Begin(const char*,bool*,ImGuiWindowFlags){return true;} void End(){} void Text(const char*,...){} }
static void need(bool b,const char* msg){if(!b)throw std::runtime_error(msg);}
static std::vector<unsigned char> bytes(const std::string& p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
static void be(std::vector<std::uint8_t>& p,std::uint32_t v,int n){for(int i=n-1;i>=0;--i)p.push_back(static_cast<std::uint8_t>(v>>(i*8)));}
static void fixture(const std::string& path){
 std::vector<std::uint8_t> data{'m','o','d','u','l','e',' ','c','o','n','t','r','a','c','t'};
 std::uint32_t crc=~0u;for(auto v:data){crc^=v;for(int i=0;i<8;++i)crc=(crc>>1)^(0xedb88320u&(0u-(crc&1)));}crc=~crc;
 std::vector<std::uint8_t> a{'S','W',1,7,8,'t','e','s','t','.','b','i','n'};be(a,data.size(),4);be(a,crc,4);be(a,1,2);a.resize(64);
 std::vector<std::uint8_t> b{'S','W',2,7,0,0};be(b,data.size(),2);b.insert(b.end(),data.begin(),data.end());
 std::vector<std::uint8_t> c{'S','W',3,7,0,1};be(c,crc,4);
 std::ofstream f(path,std::ios::binary);for(auto p:{a,b,c}){ewaib::Record r;r.flags=ewaib::CrcKnown|ewaib::CrcValid;r.payload=p;auto v=ewaib::encode(r);f.write(reinterpret_cast<const char*>(v.data()),v.size());}ewaib::Record end;end.kind=ewaib::Kind::End;auto v=ewaib::encode(end);f.write(reinterpret_cast<const char*>(v.data()),v.size());
}
int main(int argc,char**argv){try{
 std::string out=argc>=3?argv[2]:(std::filesystem::current_path()/"module_contract").string();
 std::string input=argc>=3?argv[1]:out+".ewr";
 if(argc<3)fixture(input);
 auto mid=ewaib::FY4EwaibDemod::getInstance(input,out,{});mid->setInputType(DATA_FILE);mid->setOutputType(DATA_FILE);mid->process();need(mid->getOutputs().size()==1,"mid output missing");
 auto tail=ewaib::FY4EwaibAssembler::getInstance(mid->getOutputs()[0],out,{});tail->setInputType(DATA_FILE);tail->setOutputType(DATA_FILE);tail->process();need(!tail->getOutputs().empty(),"file assembly missing");
 auto sm=ewaib::FY4EwaibDemod::getInstance("",out+"_stream",{{"save_sw_records",true}});auto st=ewaib::FY4EwaibAssembler::getInstance("",out+"_stream",{});
 sm->setInputType(DATA_STREAM);sm->setOutputType(DATA_STREAM);st->setInputType(DATA_STREAM);st->setOutputType(DATA_FILE);
 sm->input_fifo=std::make_shared<dsp::RingBuffer<uint8_t>>(1000000);sm->output_fifo=std::make_shared<dsp::RingBuffer<uint8_t>>(1000000);st->input_fifo=sm->output_fifo;sm->input_active=true;st->input_active=true;
 auto a=std::async(std::launch::async,[&]{sm->process();});auto b=std::async(std::launch::async,[&]{st->process();});auto data=bytes(input);need(sm->input_fifo->write(data.data(),data.size())>=0,"write failure");need(a.wait_for(std::chrono::seconds(5))==std::future_status::ready,"mid EOF hang");a.get();need(b.wait_for(std::chrono::seconds(5))==std::future_status::ready,"tail EOF hang");b.get();need(st->getOutputs().size()==tail->getOutputs().size(),"stream output mismatch");need(bytes(st->getOutputs().at(0))==bytes(tail->getOutputs().at(0)),"stream content mismatch");
 need(sm->getOutputs().size()==1,"SW stream save missing");
 need(bytes(sm->getOutputs()[0])==bytes(mid->getOutputs()[0]),"saved SW differs from file pipeline");
 for(bool save:{false,true}){
  auto probe=ewaib::FY4EwaibDemod::getInstance("",out+(save?"_save_on":"_save_off"),{{"save_sw_records",save},{"save_lora_records",!save}});
  probe->setInputType(DATA_STREAM);probe->setOutputType(DATA_STREAM);
  probe->input_fifo=std::make_shared<dsp::RingBuffer<uint8_t>>(1000000);probe->output_fifo=std::make_shared<dsp::RingBuffer<uint8_t>>(1000000);
  need(probe->input_fifo->write(data.data(),data.size())>=0,"save probe input failed");probe->process();
  need(probe->getOutputs().size()==(save?1u:0u),"SW save toggle ignored");
  const auto expected_sw=bytes(mid->getOutputs()[0]);
  if(save)need(bytes(probe->getOutputs()[0])==expected_sw,"SW tee content mismatch");
  std::vector<uint8_t> wire(expected_sw.size());
  need(probe->output_fifo->read(wire.data(),wire.size())==static_cast<int>(wire.size()),"SW tee FIFO length mismatch");
  need(wire==expected_sw,"SW tee changed FIFO content");
  const auto empty_iq=out+"_empty.cs8";{std::ofstream empty(empty_iq,std::ios::binary);}
  auto lora=std::make_shared<ewaib::LoRaDemod>(empty_iq,out+(save?"_lora_on":"_lora_off"),nlohmann::json{{"samplerate",2880000},{"baseband_format","cs8"},{"save_lora_records",save},{"save_sw_records",!save}});
  lora->setInputType(DATA_FILE);lora->setOutputType(DATA_STREAM);lora->output_fifo=std::make_shared<dsp::RingBuffer<uint8_t>>(1000000);lora->process();
  need(lora->getOutputs().size()==(save?1u:0u),"LoRa save toggle ignored");
  ewaib::Record end;end.kind=ewaib::Kind::End;const auto expected=ewaib::encode(end);
  if(save)need(bytes(lora->getOutputs()[0])==expected,"LoRa save End mismatch");
 }
 auto cancel=ewaib::FY4EwaibDemod::getInstance("",out+"_cancel",{});cancel->setInputType(DATA_STREAM);cancel->setOutputType(DATA_STREAM);cancel->input_fifo=std::make_shared<dsp::RingBuffer<uint8_t>>(1000000);cancel->output_fifo=std::make_shared<dsp::RingBuffer<uint8_t>>(1000000);cancel->input_active=true;auto c=std::async(std::launch::async,[&]{cancel->process();});cancel->input_fifo->stopReader();need(c.wait_for(std::chrono::seconds(5))==std::future_status::ready,"cancel hang");c.get();cancel->stop();
 auto cascade=ewaib::FY4EwaibDemod::getInstance("",out+"_cascade",{});auto sink=ewaib::FY4EwaibAssembler::getInstance("",out+"_cascade",{});
 cascade->setInputType(DATA_STREAM);cascade->setOutputType(DATA_STREAM);sink->setInputType(DATA_STREAM);sink->setOutputType(DATA_FILE);
 cascade->input_fifo=std::make_shared<dsp::RingBuffer<uint8_t>>(1000000);cascade->output_fifo=std::make_shared<dsp::RingBuffer<uint8_t>>(1000000);sink->input_fifo=cascade->output_fifo;cascade->input_active=true;sink->input_active=true;
 auto d=std::async(std::launch::async,[&]{cascade->process();});auto e=std::async(std::launch::async,[&]{sink->process();});cascade->input_fifo->stopReader();need(d.wait_for(std::chrono::seconds(5))==std::future_status::ready,"cascade middle hang");d.get();need(e.wait_for(std::chrono::seconds(5))==std::future_status::ready,"cascade sink hang");e.get();
 // Exercise cancellation during startup and after the receiver acquired IQ.
 for(bool started:{false,true}){
  auto live=std::make_shared<ewaib::LoRaDemod>("",out+(started?"_live_active_cancel":"_live_cancel"),nlohmann::json{{"samplerate",2880000},{"decoder_threads",2}});
  live->setInputType(DATA_DSP_STREAM);live->setOutputType(DATA_FILE);live->input_stream=std::make_shared<dsp::stream<complex_t>>(8192);
  auto live_future=std::async(std::launch::async,[&]{live->process();});
  bool acquired=true;
  if(started){
   need(live->input_stream->swap(8192),"DSP cancellation setup write failed");
   const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
   while(live->status_snapshot().counters.input_samples!=8192&&std::chrono::steady_clock::now()<deadline)std::this_thread::yield();
   acquired=live->status_snapshot().counters.input_samples==8192;
  }
  live->stop();need(live_future.wait_for(std::chrono::seconds(5))==std::future_status::ready,"DSP receiver cancellation hang");live_future.get();
  need(acquired,"DSP receiver never acquired cancellation setup block");
  need(live->status_snapshot().status==ewaib::UiStatus::Stopped,"DSP cancellation status missing");
 }
 {
  constexpr std::uint64_t samples=5000000;
  auto live=std::make_shared<ewaib::LoRaDemod>("",out+"_live_producer",nlohmann::json{{"samplerate",2880000},{"live_buffer_seconds",1},{"decoder_threads",2}});
  live->setInputType(DATA_DSP_STREAM);live->setOutputType(DATA_FILE);live->input_stream=std::make_shared<dsp::stream<complex_t>>(8192);
  auto consumer=std::async(std::launch::async,[&]{live->process();});
  const auto begin=std::chrono::steady_clock::now();
  auto producer=std::async(std::launch::async,[&]{
   // Zero buffers: only stream capture handshakes may block. Never pace
   // input against decoder progress or wait for its snapshot here.
   for(std::uint64_t sent=0;sent<samples;){
    const int count=static_cast<int>(std::min<std::uint64_t>(8192,samples-sent));
    if(!live->input_stream->swap(count))return false;sent+=count;
   }
   // Zero-length EOF waits for final IQ flush, avoiding stopReader's
   // possible loss of in-flight IQ and stop()'s partial-decode cancellation.
   return live->input_stream->swap(0);
  });
  const bool producer_ready=producer.wait_for(std::chrono::seconds(5))==std::future_status::ready;
  if(!producer_ready)live->stop();
  const bool produced=producer.get();
  const double producer_seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count();
  const bool drained=consumer.wait_for(std::chrono::seconds(10))==std::future_status::ready;
  if(!drained)live->stop();consumer.get();
  const auto snapshot=live->status_snapshot();
  need(producer_ready&&produced,"DSP capture producer stalled");need(drained,"DSP natural EOF drain hang");
  need(snapshot.counters.input_samples==samples,"DSP capture lost input accounting");
  need(snapshot.status!=ewaib::UiStatus::Stopped&&snapshot.status!=ewaib::UiStatus::Failed,"DSP natural EOF treated as cancellation/failure");
  const auto records=bytes(live->getOutputs().at(0));ewaib::Record end;end.kind=ewaib::Kind::End;const auto encoded_end=ewaib::encode(end);
  need(records.size()>=encoded_end.size()&&std::equal(encoded_end.begin(),encoded_end.end(),records.end()-encoded_end.size()),"DSP natural EOF End record missing");
  std::cout<<"DSP producer samples="<<snapshot.counters.input_samples<<" seconds="<<producer_seconds<<" dropped="<<snapshot.counters.dropped_samples<<" overruns="<<snapshot.counters.overruns<<" processed="<<snapshot.processed_samples<<"\n";
  // Zero IQ decodes fast: deterministic slow-consumer/drop behavior is
  // asserted separately by live_iq_queue_contract, not inferred here.
 }
 if(argc>3){
  auto iq=std::make_shared<ewaib::LoRaDemod>(argv[3],out+"_iq",nlohmann::json{{"samplerate",2880000},{"baseband_format","cs8"},{"sf",9},{"bandwidth",812500.0}});
  iq->setInputType(DATA_FILE);iq->setOutputType(DATA_FILE);const auto begin=std::chrono::steady_clock::now();iq->process();const auto snapshot=iq->status_snapshot();
  std::cout<<"IQ records "<<iq->getOutputs().at(0)<<" wall_seconds="<<std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count()<<" input_samples="<<snapshot.counters.input_samples<<" processed_samples="<<snapshot.processed_samples<<" search_seconds="<<snapshot.search_seconds<<" decode_seconds="<<snapshot.decode_seconds<<" status="<<ewaib::uiStatusName(snapshot.status)<<"\n";
 }
 std::cout<<"PASS real-header module file/FIFO/End/neighbor-cancel/DSP-cancel/DSP-producer; files="<<tail->getOutputs().size()<<"\n";return 0;
 }catch(const std::exception&e){std::cerr<<e.what()<<"\n";return 1;}}
