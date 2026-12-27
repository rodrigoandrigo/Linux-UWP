/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "audio_session.h"
#include "external_storage.h"
#include <map>
#include <functional>
#include <sstream>
namespace moco { namespace uwp {
// Immutable topology. Live readers use only thread-safe backend status methods;
// neither this view nor the FUSE worker calls the native executor or the LKL VFS.
class BackendInventory {
public:
    struct Entry {bool directory=false,link=false;std::string text;std::function<std::string()> read;};
    std::map<std::string,Entry> entries;
    void Add(const std::string& path,std::string text={},bool link=false,std::function<std::string()> read={}) {
        for(auto at=path.find('/');at!=std::string::npos;at=path.find('/',at+1))entries[path.substr(0,at)].directory=true;
        entries[path]={false,link,std::move(text),std::move(read)};
    }
    std::vector<std::string> Children(const std::string& path)const {
        std::vector<std::string> names;const auto prefix=path+'/';
        for(auto i=entries.lower_bound(prefix);i!=entries.end() && i->first.compare(0,prefix.size(),prefix)==0;++i){const auto name=i->first.substr(prefix.size());if(name.find('/')==std::string::npos)names.push_back(name);}return names;
    }
};
struct BackendVolume {std::string name,target,filesystem;unsigned major=0,minor=0;std::uint64_t bytes=0;bool readOnly=false;};
inline std::shared_ptr<const BackendInventory> BuildBackendInventory(const std::vector<BackendVolume>& volumes,
    std::shared_ptr<AudioSession> audio,std::shared_ptr<ExternalStorage> external,bool usbMounted) {
    auto out=std::make_shared<BackendInventory>();auto& b=*out;
    const std::string platform="/sys/devices/platform/moco-uwp";
    auto sys=[&](std::string p,std::string text){b.Add("sys/"+p,std::move(text));};
    auto link=[&](std::string p,std::string target){b.Add("sys/"+p,std::move(target),true);};
    const std::string root="devices/platform/moco-uwp";
    sys(root+"/uevent","DRIVER=moco-uwp\nMODALIAS=platform:moco-uwp\n");
    sys(root+"/scope","virtual UWP backends; not physical Xbox hardware enumeration\n");
    auto device=[&](const std::string& category,const std::string& name,const std::string& canonical,unsigned major,unsigned minor,const std::string& devname){
        link("class/"+category+'/'+name,"/sys/"+canonical);sys(canonical+"/dev",std::to_string(major)+':'+std::to_string(minor)+'\n');
        sys(canonical+"/uevent","MAJOR="+std::to_string(major)+"\nMINOR="+std::to_string(minor)+"\nDEVNAME="+devname+"\n");
        link("dev/char/"+std::to_string(major)+':'+std::to_string(minor),"/sys/"+canonical);link(canonical+"/subsystem","/sys/class/"+category);
    };
    const auto card=root+"/sound/card0";link("class/sound/card0","/sys/"+card);sys(card+"/id",std::string(capabilities::AudioId)+'\n');sys(card+"/number","0\n");
    device("sound","controlC0",card+"/controlC0",116,0,"snd/controlC0");link(card+"/controlC0/device","/sys/"+card);
    device("sound","pcmC0D0p",card+"/pcmC0D0p",116,16,"snd/pcmC0D0p");link(card+"/pcmC0D0p/device","/sys/"+card);
    device("drm","card0",root+"/drm/card0",226,0,"dri/card0");link(root+"/drm/card0/device",platform);
    link("class/drm/card0-Virtual-1",platform+"/drm/card0/card0-Virtual-1");
    const auto connector=root+"/drm/card0/card0-Virtual-1";
    const auto mode=std::to_string(capabilities::Width)+'x'+std::to_string(capabilities::Height);
    sys(connector+"/status","connected\n");sys(connector+"/modes",mode+'\n');
    sys(root+"/drm/card0/backend",std::string(capabilities::VideoDriver)+"\nscanout="+mode+"@"+std::to_string(capabilities::Refresh)+"\nrender_node=none\nprime=unsupported\n");
    b.Add("proc/asound/cards"," 0 ["+std::string(capabilities::AudioId)+"            ]: "+capabilities::AudioDriver+" - "+capabilities::AudioName+"\n                      "+capabilities::AudioLongName+"\n");
    b.Add("proc/asound/pcm","00-00: MoCo UWP PCM : XAudio2 playback : playback "+std::to_string(capabilities::AudioStreams)+"\n");
    b.Add("proc/asound/devices","  0: [ 0]   : control\n 16: [ 0- 0]: digital audio playback\n");
    b.Add("proc/asound/card0/id",std::string(capabilities::AudioId)+'\n');
    b.Add("proc/asound/card0/pcm0p/info",{},false,[audio]{return "card: 0\ndevice: 0\nsubdevice: 0\nstream: PLAYBACK\nid: "+std::string(capabilities::AudioId)+"\nname: "+capabilities::PcmName+"\nsubname: "+capabilities::PcmSubname+"\nclass: 0\nsubclass: 0\nsubdevices_count: "+std::to_string(capabilities::AudioStreams)+"\nsubdevices_avail: "+std::to_string(audio?audio->Available():0)+'\n';});
    sys(root+"/sound/capabilities","direction=playback\nformats=U8 S16_LE\nrate_min="+std::to_string(capabilities::RateMin)+"\nrate_max="+std::to_string(capabilities::RateMax)+"\nchannels_min="+std::to_string(capabilities::ChannelsMin)+"\nchannels_max="+std::to_string(capabilities::ChannelsMax)+"\ncapture=unsupported\n");
    std::string partitions="major minor  #blocks  name\n\n",mounts="rootfs / rootfs rw 0 0\ndevpts /dev/pts devpts rw 0 0\ntmpfs /dev/shm tmpfs rw,nosuid,nodev 0 0\n";
    for(const auto& v:volumes) {
        const auto canonical="devices/virtual/block/"+v.name;link(canonical+"/subsystem","/sys/class/block");link("block/"+v.name,"/sys/"+canonical);link("class/block/"+v.name,"/sys/"+canonical);
        link("dev/block/"+std::to_string(v.major)+':'+std::to_string(v.minor),"/sys/"+canonical);
        sys(canonical+"/dev",std::to_string(v.major)+':'+std::to_string(v.minor)+'\n');sys(canonical+"/size",std::to_string(v.bytes/512)+'\n');sys(canonical+"/ro",v.readOnly?"1\n":"0\n");sys(canonical+"/removable","0\n");sys(canonical+"/queue/logical_block_size","512\n");sys(canonical+"/queue/physical_block_size","512\n");
        sys(canonical+"/uevent","MAJOR="+std::to_string(v.major)+"\nMINOR="+std::to_string(v.minor)+"\nDEVNAME="+v.name+"\nDEVTYPE=disk\n");sys(canonical+"/backend","file-image\n");
        partitions+=' '+std::to_string(v.major)+' '+std::to_string(v.minor)+' '+std::to_string(v.bytes/1024)+' '+v.name+'\n';
        mounts+="/dev/"+v.name+' '+v.target+' '+v.filesystem+' '+(v.readOnly?"ro":"rw")+(v.target=="/mnt/data"?",nosuid,nodev":"")+" 0 0\n";
    }
    mounts+="uwp-namespace /proc fuse ro,nosuid,nodev 0 0\nuwp-namespace /sys fuse ro,nosuid,nodev 0 0\n";
    if(usbMounted && external){mounts+="uwp-namespace /mnt/usb fuse "+std::string(external->Writable()?"rw":"ro")+",nosuid,nodev 0 0\n";
        sys(root+"/storage/removable/backend",external->Stats().fixture?"script-fixture\n":"Windows.Storage\n");sys(root+"/storage/removable/fixture",external->Stats().fixture?"1\n":"0\n");sys(root+"/storage/removable/raw_block","0\n");sys(root+"/storage/removable/writable",external->Writable()?"1\n":"0\n");
        b.Add("sys/"+root+"/storage/removable/roots",{},false,[external]{return std::to_string(external->Stats().roots)+'\n';});
    }
    b.Add("proc/partitions",partitions);b.Add("proc/mounts",mounts);
    b.Add("proc/moco-backends","schema=moco-backends-v1\naudio=ALSA-over-XAudio2 playback-only\nvideo=virtual-KMS-over-UWP\nstorage=file-images-and-brokered-files\nphysical_hardware_enumeration=0\nrender_node=none\n");
    return out;
}
} }
