// SPDX-License-Identifier: GPL-3.0-only
#include "core/plugin.h"
#include "core/module.h"
#include "src/modules.h"
class EwaibSupport : public satdump::Plugin {
public:
    std::string getID() override { return "fy4_ewaib_support"; }
    void init() override { satdump::eventBus->register_handler<RegisterModulesEvent>(register_modules); }
    static void register_modules(const RegisterModulesEvent& evt) {
        REGISTER_MODULE_EXTERNAL(evt.modules_registry,ewaib::LoRaDemod);
        REGISTER_MODULE_EXTERNAL(evt.modules_registry,ewaib::FY4EwaibDemod);
        REGISTER_MODULE_EXTERNAL(evt.modules_registry,ewaib::FY4EwaibAssembler);
    }
};
PLUGIN_LOADER(EwaibSupport)
