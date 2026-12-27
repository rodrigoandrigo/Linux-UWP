/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
namespace moco { namespace uwp { namespace capabilities {
constexpr char AudioId[]="UWP",AudioDriver[]="MoCoUWP",AudioName[]="MoCo UWP";
constexpr char AudioLongName[]="Linux PCM playback through UWP XAudio2",PcmName[]="MoCo UWP PCM",PcmSubname[]="XAudio2 playback";
constexpr unsigned AudioStreams=8,RateMin=8000,RateMax=192000,ChannelsMin=1,ChannelsMax=2;
constexpr unsigned Width=1280,Height=720,Refresh=60;
constexpr char VideoDriver[]="moco-uwp",VideoDescription[]="UWP virtual KMS scanout";
} } }
