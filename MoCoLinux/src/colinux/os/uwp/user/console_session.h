/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "programs/utf8_text.h"
#include <string>
#include <cstdint>
namespace moco { namespace uwp {
class Utf8Stream {
public:
    std::wstring Feed(const std::string& bytes) {
        pending_+=bytes;std::wstring out;std::size_t at=0;
        while(at<pending_.size()) {
            std::uint32_t code=0;const auto count=moco_utf8_decode(reinterpret_cast<const unsigned char*>(pending_.data()+at),pending_.size()-at,&code);
            if(!count)break;at+=count;
            if(code<=0xffff)out+=static_cast<wchar_t>(code);
            else {code-=0x10000;out+=static_cast<wchar_t>(0xd800+(code>>10));out+=static_cast<wchar_t>(0xdc00+(code&1023));}
        }
        pending_.erase(0,at);return out;
    }
private:std::string pending_;
};
class ConsoleSession {
public:
    bool ready=false,desktop=false,requested=false;
    bool CanOpenDesktop() const {return ready && !desktop && !requested;}
    void Submitted(const std::string& input) {transcript_.clear();ready=false;if(input=="session\n" || input=="wayland\n" || input=="desktop\n") requested=true;}
    void Observe(const std::string& output) {
        transcript_+=output;
        const auto prompt=transcript_.rfind("linux$ ");
        const auto started=transcript_.rfind("client-files: frame callback OK");
        if(started!=std::string::npos && (prompt==std::string::npos || started>prompt)) {desktop=true;requested=false;}
        if(prompt!=std::string::npos && (started==std::string::npos || prompt>started)) {ready=true;desktop=requested=false;}
        if(transcript_.size()>32768) transcript_.erase(0,transcript_.size()-32768);
    }
private:std::string transcript_;
};
} }
