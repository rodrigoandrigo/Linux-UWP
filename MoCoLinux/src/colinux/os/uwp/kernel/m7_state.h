/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <array>
#include <string>
namespace moco { namespace uwp { namespace kernel {
struct M7Stages {
    std::array<const char*,5> names={{"static_tls","pthreads","musl_loader","dynamic_tls","dlopen_dlclose"}};
    std::array<std::string,5> states={{"not-run","not-run","not-run","not-run","not-run"}};
    bool invalid=false;
    void Line(const std::string& line) {
        for(unsigned i=0;i<names.size();++i) {
            if(line==std::string("M7 ")+names[i]+" begin") {
                const bool predecessor=!i || states[i-1]=="pass" || (i==4 && states[3]=="running");
                if(states[i]!="not-run" || !predecessor) invalid=true;else states[i]="running";
            }
            if(line==std::string("M7 ")+names[i]+" pass") {if(states[i]!="running") invalid=true;else states[i]="pass";}
        }
    }
    void Finish() {for(auto& state:states) if(state=="running") state="fail";}
    bool Passed() const {if(invalid) return false;for(const auto& state:states) if(state!="pass") return false;return true;}
    std::string Json() const {
        std::string out="{";for(unsigned i=0;i<names.size();++i) {if(i) out+=",";out+="\""+std::string(names[i])+"\":\""+states[i]+"\"";}return out+"}";
    }
};
} } }
