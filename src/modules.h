// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "core/module.h"
#include "records.h"
#include "module_ui.h"
#include <atomic>
#include <chrono>
namespace ewaib {
class Module : public ProcessingModule {
protected:
    int stage;
    UiState ui;
    UiSnapshot rendered_snapshot;
    std::chrono::steady_clock::time_point rendered_at{};
    void publish_stats();
    std::atomic<bool> stopped{false};
    std::atomic<std::uint64_t> accepted{0}, rejected{0};
    void run_lora();
    void run_records();
public:
    Module(std::string input,std::string output,nlohmann::json parameters,int stage);
    std::vector<ModuleDataType> getInputTypes() override;
    std::vector<ModuleDataType> getOutputTypes() override;
    void stop() override;
    void process() override;
    void drawUI(bool window) override;
    UiSnapshot status_snapshot() const { return ui.snapshot(); }
};
#define EWAIB_MODULE(Class, Id, Stage) \
class Class : public Module { public: \
 Class(std::string i,std::string o,nlohmann::json p):Module(i,o,p,Stage){} \
 static std::string getID(){return Id;} \
 std::string getIDM() override{return getID();} \
 static std::vector<std::string> getParameters(){return {"samplerate","baseband_format","sf","bandwidth","cfo_hz","iq_inverted","ldro","start_timestamp","decoder_threads","live_buffer_seconds","save_lora_records","save_sw_records"};} \
 static std::shared_ptr<ProcessingModule> getInstance(std::string i,std::string o,nlohmann::json p){return std::make_shared<Class>(i,o,p);} \
};
EWAIB_MODULE(LoRaDemod,"lora_demod",0)
EWAIB_MODULE(FY4EwaibDemod,"fy4_ewaib_demod",1)
EWAIB_MODULE(FY4EwaibAssembler,"fy4_ewaib_assembler",2)
#undef EWAIB_MODULE
}
