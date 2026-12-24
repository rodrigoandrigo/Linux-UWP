/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <cstdint>
#include <cstddef>
namespace moco { namespace uwp { namespace kernel { namespace alsa {
// Fixed-width Linux x86-64 UAPI, independent of Windows' 32-bit long.
struct Interval {std::uint32_t min,max,flags;};
struct Mask {std::uint32_t bits[8];};
struct HwParams {std::uint32_t flags;Mask masks[3],mres[5];Interval intervals[12],ires[9];std::uint32_t rmask,cmask,info,msbits,rate_num,rate_den;std::uint64_t fifo_size;unsigned char sync[16],reserved[48];};
struct SwParams {std::int32_t tstamp_mode;std::uint32_t period_step,sleep_min,pad;std::uint64_t avail_min,xfer_align,start_threshold,stop_threshold,silence_threshold,silence_size,boundary;std::uint32_t proto,tstamp_type;unsigned char reserved[56];};
struct Info {std::uint32_t device,subdevice;std::int32_t stream,card;char id[64],name[80],subname[32];std::int32_t dev_class,dev_subclass;std::uint32_t subdevices_count,subdevices_avail;unsigned char pad[16],reserved[64];};
struct CardInfo {std::int32_t card,pad;char id[16],driver[16],name[32],longname[80],reserved[16],mixername[80],components[128];};
struct Time {std::int64_t seconds,nanoseconds;};
struct Status {std::int32_t state,pad;Time trigger_tstamp,tstamp;std::uint64_t appl_ptr,hw_ptr;std::int64_t delay;std::uint64_t avail,avail_max,overrange;std::int32_t suspended_state;std::uint32_t audio_tstamp_data;Time audio_tstamp,driver_tstamp;std::uint32_t accuracy;unsigned char reserved[20];};
struct Sync {std::uint32_t flags,pad;union {struct {std::int32_t state,pad;std::uint64_t hw_ptr;Time tstamp;std::int32_t suspended_state,pad2;Time audio_tstamp;} status;unsigned char reserved[64];} s;union {struct {std::uint64_t appl_ptr,avail_min;} control;unsigned char reserved[64];} c;};
struct Transfer {std::int64_t result;std::uint64_t buffer,frames;};
static_assert(sizeof(HwParams)==608 && offsetof(HwParams,intervals)==260,"ALSA hw ABI");
static_assert(sizeof(SwParams)==136 && sizeof(Status)==152 && sizeof(Sync)==136 && sizeof(Info)==288 && sizeof(CardInfo)==376 && sizeof(Transfer)==24,"ALSA x64 ABI");
} } } }
