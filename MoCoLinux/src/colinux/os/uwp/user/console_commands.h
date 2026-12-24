/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "console_session.h"
#include "user_devices.h"
namespace moco { namespace uwp {
inline bool SubmitConsole(UserDevices& devices,ConsoleSession& session,const std::string& line) {
    if(line.empty() || line.back()!='\n' || line.size()>255 || !devices.FeedConsole(line))return false;
    session.Submitted(line);return true;
}
inline bool OpenConsoleDesktop(UserDevices& devices,ConsoleSession& session) {
    if(!session.CanOpenDesktop())return false;devices.ResetInput();return SubmitConsole(devices,session,"session\n");
}
} }
