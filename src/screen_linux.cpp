#include "screen.hpp"
#include "output-power.h"
#include "virtual-pointer.h"

#include <X11/Xlib.h>
#include <X11/extensions/dpms.h>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <vector>

namespace {
struct Output {
    wl_output* output;
    zwlr_output_power_v1* power=nullptr;
    int mode=-1;
};

struct Wayland {
    wl_display* display=wl_display_connect(nullptr);
    wl_registry* registry=nullptr;
    zwlr_output_power_manager_v1* manager=nullptr;
    std::vector<Output> outputs;

    ~Wayland() {
        for (auto& out:outputs) {
            if (out.power) zwlr_output_power_v1_destroy(out.power);
            wl_output_destroy(out.output);
        }
        if (manager) zwlr_output_power_manager_v1_destroy(manager);
        if (registry) wl_registry_destroy(registry);
        if (display) wl_display_disconnect(display);
    }

    static void bind(void* data,wl_registry* registry,uint32_t name,const char* type,uint32_t) {
        auto& self=*static_cast<Wayland*>(data);
        if (std::strcmp(type,wl_output_interface.name)==0) {
            auto output=wl_registry_bind(registry,name,&wl_output_interface,1);
            self.outputs.push_back({static_cast<wl_output*>(output)});
        } else if (std::strcmp(type,zwlr_output_power_manager_v1_interface.name)==0) {
            auto manager=wl_registry_bind(registry,name,&zwlr_output_power_manager_v1_interface,1);
            self.manager=static_cast<zwlr_output_power_manager_v1*>(manager);
        }
    }

    std::optional<bool> apply(std::optional<bool> target) {
        if (!display) return {};
        static const wl_registry_listener globals{bind,[](void*,wl_registry*,uint32_t){}};
        static const zwlr_output_power_v1_listener events{
            [](void* data,zwlr_output_power_v1*,uint32_t mode){static_cast<Output*>(data)->mode=int(mode);},
            [](void* data,zwlr_output_power_v1*){static_cast<Output*>(data)->mode=-1;}
        };
        registry=wl_display_get_registry(display);
        wl_registry_add_listener(registry,&globals,this);
        if (wl_display_roundtrip(display)<0 || !manager || outputs.empty()) return {};
        // Stop discovery before handing pointers into the vector to Wayland.
        wl_registry_destroy(registry);
        registry=nullptr;
        for (auto& out:outputs) {
            out.power=zwlr_output_power_manager_v1_get_output_power(manager,out.output);
            zwlr_output_power_v1_add_listener(out.power,&events,&out);
        }
        if (wl_display_roundtrip(display)<0) return {};
        for (auto& out:outputs) if (out.mode<0) return {};
        if (target) {
            for (auto& out:outputs)
                zwlr_output_power_v1_set_mode(out.power,*target ? ZWLR_OUTPUT_POWER_V1_MODE_ON :
                                                                ZWLR_OUTPUT_POWER_V1_MODE_OFF);
            if (wl_display_roundtrip(display)<0) return {};
        }
        for (auto& out:outputs)
            if (out.mode<0 || out.mode!=outputs.front().mode) return {};
        return outputs.front().mode==ZWLR_OUTPUT_POWER_V1_MODE_ON;
    }
};

std::optional<bool> x11(std::optional<bool> target) {
    std::unique_ptr<Display,decltype(&XCloseDisplay)> display(XOpenDisplay(nullptr),XCloseDisplay);
    auto d=display.get();
    int event,error;
    if (!d || !DPMSQueryExtension(d,&event,&error) || !DPMSCapable(d)) return {};
    BOOL enabled;
    CARD16 mode;
    if (!DPMSInfo(d,&mode,&enabled)) return {};
    if (target) {
        if (!enabled && !DPMSEnable(d)) return {};
        if (!DPMSForceLevel(d,*target ? DPMSModeOn : DPMSModeOff) || !DPMSInfo(d,&mode,&enabled))
            return {};
    }
    return mode==DPMSModeOn;
}
} // namespace

bool desktop::raspberryPi() {
    std::string model;
    for (auto file:{"/proc/device-tree/model","/sys/firmware/devicetree/base/model"}) {
        std::ifstream input(file);
        if (std::getline(input,model,'\0')) return model.rfind("Raspberry Pi",0)==0;
    }
    return false;
}

void desktop::initThreads() { XInitThreads(); }

std::optional<bool> desktop::screenPower(std::optional<bool> requested) {
    if (std::getenv("WAYLAND_DISPLAY")) return Wayland{}.apply(requested);
    if (std::getenv("DISPLAY")) return x11(requested);
    return {};
}

void desktop::nudgePointer() {
    if (!std::getenv("WAYLAND_DISPLAY")) return; // X11 needs no help
    std::unique_ptr<wl_display,decltype(&wl_display_disconnect)> display(wl_display_connect(nullptr),wl_display_disconnect);
    if (!display) return;
    zwlr_virtual_pointer_manager_v1* manager=nullptr;
    static const wl_registry_listener globals{
        [](void* data,wl_registry* registry,uint32_t name,const char* type,uint32_t) {
            if (std::strcmp(type,zwlr_virtual_pointer_manager_v1_interface.name)==0)
                *static_cast<zwlr_virtual_pointer_manager_v1**>(data)=static_cast<zwlr_virtual_pointer_manager_v1*>(
                    wl_registry_bind(registry,name,&zwlr_virtual_pointer_manager_v1_interface,1));
        },
        [](void*,wl_registry*,uint32_t){}
    };
    auto registry=wl_display_get_registry(display.get());
    wl_registry_add_listener(registry,&globals,&manager);
    if (wl_display_roundtrip(display.get())>=0 && manager) {
        auto pointer=zwlr_virtual_pointer_manager_v1_create_virtual_pointer(manager,nullptr);
        uint32_t time=0;
        for (int step:{1,-1}) {
            zwlr_virtual_pointer_v1_motion(pointer,++time,wl_fixed_from_int(step),wl_fixed_from_int(step));
            zwlr_virtual_pointer_v1_frame(pointer);
            wl_display_roundtrip(display.get());
        }
        zwlr_virtual_pointer_v1_destroy(pointer);
        zwlr_virtual_pointer_manager_v1_destroy(manager);
    }
    wl_registry_destroy(registry);
    wl_display_flush(display.get());
}
