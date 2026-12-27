/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "external_storage.h"
#include "diagnostic_log.h"
#include <roapi.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Search.h>
#include <winrt/Windows.Storage.FileProperties.h>
#include <winrt/Windows.Storage.Streams.h>
#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
namespace moco { namespace uwp {
namespace {
using namespace winrt::Windows::Storage;
using namespace winrt::Windows::Storage::Streams;
using namespace winrt::Windows::Foundation;
thread_local const std::atomic<bool>* cancellation=nullptr;
struct CancelScope {const std::atomic<bool>* previous;explicit CancelScope(const std::atomic<bool>* value):previous(cancellation){cancellation=value;}~CancelScope(){cancellation=previous;}};
template<class Operation> auto Await(const Operation& operation) {
    struct Completion {winrt::handle event{CreateEventExW(nullptr,nullptr,0,EVENT_MODIFY_STATE|SYNCHRONIZE)};};
    auto completion=std::make_shared<Completion>();if(!completion->event)winrt::throw_last_error();
    operation.Completed([completion](auto const&,AsyncStatus){SetEvent(completion->event.get());});
    const auto deadline=GetTickCount64()+10000;
    for(;;) {
        if(cancellation && cancellation->load()){operation.Cancel();throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED));}
        const auto wait=WaitForSingleObjectEx(completion->event.get(),50,FALSE);if(wait==WAIT_OBJECT_0)break;
        if(wait!=WAIT_TIMEOUT || GetTickCount64()>=deadline){operation.Cancel();throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_TIMEOUT));}
    }
    return operation.GetResults();
}
bool Name(const std::string& value) {
    if(value.empty() || value.size()>255 || value=="." || value==".." || value.back()=='.' || value.back()==' ' || value.find_first_of("/\\:<>\"|?*")!=std::string::npos)return false;
    for(unsigned char c:value)if(c<32)return false;
    auto base=value.substr(0,value.find('.'));std::transform(base.begin(),base.end(),base.begin(),[](unsigned char c){return static_cast<char>(c>='a' && c<='z'?c-32:c);});
    if(base=="CON" || base=="PRN" || base=="AUX" || base=="NUL" || (base.size()==4 && (base.substr(0,3)=="COM" || base.substr(0,3)=="LPT") && base[3]>='1' && base[3]<='9'))return false;
    return true;
}
bool Allowed(const std::string& name) {
    const auto at=name.find_last_of('.');if(at==std::string::npos)return false;auto extension=name.substr(at);
    std::transform(extension.begin(),extension.end(),extension.begin(),[](unsigned char c){return c>='A' && c<='Z'?static_cast<char>(c+32):static_cast<char>(c);});
    const char* types[]={".txt",".json",".jsonl",".cfg",".conf",".log",".sh",".elf",".moco",".moco-tmp",".so",".img",".raw",".bin",".png",".jpg",".jpeg",".bmp",".pdf",".zip",".tar",".gz"};
    for(auto type:types)if(extension==type)return true;return false;
}
std::string Label(const IStorageItem& item) {
    auto label=winrt::to_string(item.Name());for(auto& c:label)if(c=='/' || c=='\\' || c==':' || c=='\0')c='_';
    if(label.empty() || label=="." || label=="..")label="USB";return label;
}
class BrokerStorage final : public ExternalStorage {
    struct Node {IStorageItem item{nullptr};bool root=false;std::string name;std::uint64_t parent=0;bool linked=true;};
    struct File {IRandomAccessStream stream{nullptr};std::uint64_t node=0;unsigned access=0;};
    std::map<std::uint64_t,Node> nodes_;
    std::map<std::string,std::uint64_t> keys_;
    std::map<std::uint64_t,File> files_;
    std::uint64_t nextNode_=2,nextFile_=1;
    std::wstring fixture_;
    StorageFolder root_{nullptr};bool apartment_=false,writable_=false;
    std::atomic<bool> suspended_{false};
    mutable std::mutex statsMutex_;ExternalStats stats_;
    std::int64_t Error(HRESULT hr) {
        {std::lock_guard<std::mutex> lock(statsMutex_);++stats_.errors;stats_.lastHresult=hr;}
        diagnostics::Emit("usb","broker operation failed; HRESULT="+std::to_string(static_cast<std::int32_t>(hr)));
        if(hr==E_ACCESSDENIED)return -13;
        if(hr==HRESULT_FROM_WIN32(ERROR_WRITE_PROTECT))return -30;
        if(hr==HRESULT_FROM_WIN32(ERROR_DISK_FULL) || hr==HRESULT_FROM_WIN32(ERROR_HANDLE_DISK_FULL))return -28;
        if(hr==HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS) || hr==HRESULT_FROM_WIN32(ERROR_FILE_EXISTS))return -17;
        if(hr==HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION) || hr==HRESULT_FROM_WIN32(ERROR_LOCK_VIOLATION))return -16;
        if(hr==HRESULT_FROM_WIN32(ERROR_DIR_NOT_EMPTY))return -39;
        if(hr==HRESULT_FROM_WIN32(ERROR_NOT_SAME_DEVICE))return -18;
        if(hr==HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED))return -4;
        if(hr==HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) || hr==HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND))return -2;
        if(hr==HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED) || hr==HRESULT_FROM_WIN32(ERROR_NOT_READY))return -19;
        if(hr==E_INVALIDARG)return -22;if(hr==HRESULT_FROM_WIN32(ERROR_TIMEOUT))return -110;return -5;
    }
    template<class F> std::int64_t Call(F action,bool closing=false) {
        CancelScope scope(closing?nullptr:&suspended_);if(!closing && suspended_.load())return -4;
        {std::lock_guard<std::mutex> lock(statsMutex_);++stats_.calls;}
        try{return action();}catch(const winrt::hresult_error& error){return Error(error.code());}catch(const std::bad_alloc&){return -12;}catch(...){return Error(E_FAIL);}
    }
    std::int64_t Root() {
        if(!root_)root_=fixture_.empty()?KnownFolders::RemovableDevices():Await(StorageFolder::GetFolderFromPathAsync(fixture_));return 0;
    }
    std::int64_t Register(std::uint64_t parent,const IStorageItem& item,const std::string& name,bool root,ExternalItem& out) {
        const auto canonical=root?name:winrt::to_string(item.Name());
        const auto key=std::to_string(parent)+"/"+canonical;auto existing=keys_.find(key);std::uint64_t id;
        if(existing!=keys_.end())id=existing->second;
        else {if(nodes_.size()>=32768)return -28;id=nextNode_++;keys_.emplace(key,id);}
        nodes_[id]={item,root,canonical,parent,true};out={};out.id=id;out.name=canonical;out.directory=item.IsOfType(StorageItemTypes::Folder);return 0;
    }
    std::int64_t Parent(std::uint64_t id,StorageFolder& folder) {
        if(!writable_ || id==1)return -30;
        const auto node=nodes_.find(id);if(node==nodes_.end() || !node->second.linked)return -2;
        folder=node->second.item.try_as<StorageFolder>();return folder?0:-20;
    }
    std::uint64_t Volume(std::uint64_t id)const {
        for(unsigned depth=0;depth<32768 && id>1;++depth){auto node=nodes_.find(id);if(node==nodes_.end())return 0;if(node->second.root)return id;id=node->second.parent;}return 0;
    }
    void UnlinkNode(std::uint64_t id) {auto& node=nodes_.at(id);keys_.erase(std::to_string(node.parent)+"/"+node.name);node.linked=false;}
    void Mutated() {std::lock_guard<std::mutex> lock(statsMutex_);++stats_.mutations;}
    std::int64_t FlushFile(File& file) {
        if(!file.access)return 0;
        if(!Await(file.stream.FlushAsync()))return -5;
        std::lock_guard<std::mutex> lock(statsMutex_);++stats_.flushes;return 0;
    }
public:
    explicit BrokerStorage(std::wstring fixture,bool writable):fixture_(std::move(fixture)),writable_(writable){stats_.fixture=!fixture_.empty();}
    bool Writable()const override{return writable_;}
    void Suspend(bool value)override{suspended_.store(value);}
    std::int64_t Initialize() override {
        const auto hr=RoInitialize(RO_INIT_MULTITHREADED);if(FAILED(hr))return Error(hr);apartment_=true;return 0;
    }
    void Finish() override {
        const auto error=FlushAll();if(error)diagnostics::Emit("usb","final flush failed; errno="+std::to_string(error));
        for(auto& entry:files_)try{entry.second.stream.Close();}catch(...){}
        files_.clear();nodes_.clear();keys_.clear();root_=nullptr;if(apartment_){RoUninitialize();apartment_=false;}
    }
    std::int64_t List(std::uint64_t parent,std::vector<ExternalItem>& output) override {
        return Call([&]()->std::int64_t {
            StorageFolder folder{nullptr};if(parent==1){Root();folder=root_;}else {auto node=nodes_.find(parent);if(node==nodes_.end())return -2;folder=node->second.item.try_as<StorageFolder>();if(!folder)return -20;}
            std::vector<ExternalItem> items;unsigned index=0;
            for(;;) {
                auto page=Await(folder.GetItemsAsync(index,128));if(!page.Size())break;
                for(auto const& item:page) {
                    const bool directory=item.IsOfType(StorageItemTypes::Folder);if(parent==1 && !directory)continue;
                    auto name=parent==1?Label(item):winrt::to_string(item.Name());if(!Name(name) || (!directory && !Allowed(name)))continue;
                    if(parent==1){const auto original=name;unsigned suffix=1;while(std::any_of(items.begin(),items.end(),[&](const ExternalItem& e){return e.name==name;}))name=original+"-"+std::to_string(suffix++);}
                    ExternalItem entry;const auto error=Register(parent,item,name,parent==1,entry);if(error)return error;items.push_back(std::move(entry));if(items.size()>8192)return -75;
                }
                index+=page.Size();if(index>65536)return -75;
            }
            if(parent==1){std::lock_guard<std::mutex> lock(statsMutex_);stats_.roots=static_cast<unsigned>(items.size());}
            output=std::move(items);return 0;
        });
    }
    std::int64_t Lookup(std::uint64_t parent,const std::string& name,ExternalItem& output) override {
        if(!Name(name))return -22;
        if(parent==1){std::vector<ExternalItem> roots;const auto error=List(1,roots);if(error)return error;for(const auto& item:roots)if(item.name==name)return Attr(item.id,output);return -2;}
        return Call([&]()->std::int64_t {
            const auto node=nodes_.find(parent);if(node==nodes_.end())return -2;const auto folder=node->second.item.try_as<StorageFolder>();if(!folder)return -20;
            const auto item=Await(folder.TryGetItemAsync(winrt::to_hstring(name)));if(!item)return -2;
            if(!item.IsOfType(StorageItemTypes::Folder) && !Allowed(name))return -2;
            const auto error=Register(parent,item,name,false,output);if(error)return error;return Attr(output.id,output);
        });
    }
    std::int64_t Attr(std::uint64_t id,ExternalItem& output) override {
        if(id==1){output={};output.id=1;output.directory=true;return 0;}
        return Call([&]()->std::int64_t {
            if(id==1){output={};output.id=1;output.directory=true;return 0;}
            const auto node=nodes_.find(id);if(node==nodes_.end())return -2;
            output={};output.id=id;output.name=node->second.name;output.directory=node->second.item.IsOfType(StorageItemTypes::Folder);
            for(const auto& file:files_)if(file.second.node==id){output.size=file.second.stream.Size();return 0;}
            if(!node->second.linked)return -116;
            if(!output.directory){auto file=node->second.item.as<StorageFile>();auto properties=Await(file.GetBasicPropertiesAsync());output.size=properties.Size();const auto ticks=properties.DateModified().time_since_epoch().count();output.modified=ticks/10000000-11644473600LL;}
            return 0;
        });
    }
    std::int64_t Open(std::uint64_t id,std::uint64_t& handle,unsigned flags=0) override {
        if((flags&3)==3)return -22;if((flags&3) && !writable_)return -30;
        return Call([&]()->std::int64_t {
            if(files_.size()>=256)return -24;const auto node=nodes_.find(id);if(node==nodes_.end())return -2;
            if(!node->second.linked)return -116;auto file=node->second.item.try_as<StorageFile>();if(!file)return -21;
            auto stream=Await(file.OpenAsync((flags&3)?FileAccessMode::ReadWrite:FileAccessMode::Read,StorageOpenOptions::AllowReadersAndWriters));handle=nextFile_++;files_.emplace(handle,File{stream,id,flags&3});return 0;
        });
    }
    std::int64_t Read(std::uint64_t handle,std::uint64_t offset,std::uint32_t size,std::vector<unsigned char>& output) override {
        if(size>65536 || offset>UINT64_MAX-size)return -22;
        return Call([&]()->std::int64_t {
            auto file=files_.find(handle);if(file==files_.end() || file->second.access==1)return -9;const auto length=file->second.stream.Size();
            const auto count=offset>=length?0:static_cast<std::uint32_t>((std::min)(std::uint64_t(size),length-offset));output.clear();if(!count)return 0;
            auto input=file->second.stream.GetInputStreamAt(offset);auto buffer=Await(input.ReadAsync(Buffer(count),count,InputStreamOptions::None));
            output.resize(buffer.Length());auto reader=DataReader::FromBuffer(buffer);reader.ReadBytes(output);reader.Close();input.Close();
            {std::lock_guard<std::mutex> lock(statsMutex_);stats_.bytes+=output.size();}return static_cast<std::int64_t>(output.size());
        });
    }
    std::int64_t Write(std::uint64_t handle,std::uint64_t offset,const unsigned char* bytes,std::uint32_t size) override {
        if(!writable_)return -30;if(size>65536 || offset>static_cast<std::uint64_t>(INT64_MAX)-size || (!bytes && size))return -22;
        return Call([&]()->std::int64_t {
            auto file=files_.find(handle);if(file==files_.end() || !file->second.access)return -9;
            if(!size)return 0;
            // Once a mutation is submitted, suspension must not report EINTR
            // after a successful commit. The operation retains its timeout.
            CancelScope mutation(nullptr);DataWriter writer;writer.WriteBytes(winrt::array_view<const unsigned char>(bytes,bytes+size));
            auto buffer=writer.DetachBuffer();writer.Close();auto output=file->second.stream.GetOutputStreamAt(offset);
            const auto count=Await(output.WriteAsync(buffer));const auto flushed=Await(output.FlushAsync());output.Close();
            if(!flushed || count>size)return -5;
            {std::lock_guard<std::mutex> lock(statsMutex_);stats_.written+=count;++stats_.flushes;}return count;
        });
    }
    std::int64_t Resize(std::uint64_t id,std::uint64_t handle,std::uint64_t size) override {
        if(!writable_)return -30;if(size>INT64_MAX)return -27;
        return Call([&]()->std::int64_t {
            bool temporary=false;if(!handle){auto error=Open(id,handle,2);if(error)return error;temporary=true;}
            const auto file=files_.find(handle);if(file==files_.end() || file->second.node!=id || !file->second.access){if(temporary)Close(handle);return -9;}
            std::int64_t error=0;
            try{CancelScope mutation(nullptr);file->second.stream.Size(size);error=FlushFile(file->second);}catch(...){if(temporary)Close(handle);throw;}
            if(temporary)Close(handle);if(!error)Mutated();return error;
        });
    }
    std::int64_t Create(std::uint64_t parent,const std::string& name,bool directory,ExternalItem& output) override {
        if(!Name(name))return -22;if(!directory && !Allowed(name))return -13;
        return Call([&]()->std::int64_t {
            StorageFolder folder{nullptr};auto error=Parent(parent,folder);if(error)return error;
            if(nodes_.size()>=32768)return -28;
            CancelScope mutation(nullptr);IStorageItem item{nullptr};
            if(directory)item=Await(folder.CreateFolderAsync(winrt::to_hstring(name),CreationCollisionOption::FailIfExists));
            else item=Await(folder.CreateFileAsync(winrt::to_hstring(name),CreationCollisionOption::FailIfExists));
            error=Register(parent,item,name,false,output);if(!error)Mutated();return error;
        });
    }
    std::int64_t Remove(std::uint64_t parent,const std::string& name,bool directory) override {
        if(!Name(name))return -22;
        return Call([&]()->std::int64_t {
            StorageFolder folder{nullptr};auto error=Parent(parent,folder);if(error)return error;
            ExternalItem item;error=Lookup(parent,name,item);if(error)return error;if(item.directory!=directory)return directory?-20:-21;
            if(directory){
                // StorageFolder.DeleteAsync is recursive. Never turn Linux
                // rmdir into recursive deletion (including hidden files).
                auto children=Await(nodes_.at(item.id).item.as<StorageFolder>().GetItemsAsync(0,1));return children.Size()?-39:-95;
            }
            for(const auto& file:files_)if(file.second.node==item.id)return -16;
            CancelScope mutation(nullptr);Await(nodes_.at(item.id).item.DeleteAsync(StorageDeleteOption::PermanentDelete));UnlinkNode(item.id);Mutated();return 0;
        });
    }
    std::int64_t Rename(std::uint64_t parent,const std::string& name,std::uint64_t newParent,const std::string& newName,bool noReplace) override {
        if(!Name(name) || !Name(newName))return -22;
        return Call([&]()->std::int64_t {
            StorageFolder from{nullptr},to{nullptr};auto error=Parent(parent,from);if(error)return error;error=Parent(newParent,to);if(error)return error;
            if(Volume(parent)!=Volume(newParent))return -18;
            ExternalItem item;error=Lookup(parent,name,item);if(error)return error;if(item.directory)return -95;if(!Allowed(newName))return -13;
            if(parent==newParent && name==newName)return 0;
            ExternalItem target;const auto exists=Lookup(newParent,newName,target);if(exists && exists!=-2)return exists;
            if(!exists){if(noReplace)return -17;if(target.directory)return -21;}
            // UWP sharing cannot preserve POSIX unlink/replace semantics for
            // all open streams. Refuse these cases before touching the disk.
            for(const auto& file:files_)if(file.second.node==item.id || (!exists && file.second.node==target.id))return -16;
            CancelScope mutation(nullptr);auto file=nodes_.at(item.id).item.as<StorageFile>();
            Await(file.MoveAsync(to,winrt::to_hstring(newName),noReplace?NameCollisionOption::FailIfExists:NameCollisionOption::ReplaceExisting));
            if(!exists)UnlinkNode(target.id);UnlinkNode(item.id);
            auto& node=nodes_.at(item.id);node.item=file;node.name=newName;node.parent=newParent;node.linked=true;keys_[std::to_string(newParent)+"/"+newName]=item.id;Mutated();return 0;
        });
    }
    std::int64_t Flush(std::uint64_t handle) override {
        return Call([&]()->std::int64_t{auto file=files_.find(handle);return file==files_.end()?-9:FlushFile(file->second);},true);
    }
    std::int64_t FlushAll() override {
        return Call([&]()->std::int64_t{std::int64_t error=0;for(auto& file:files_){const auto next=FlushFile(file.second);if(!error)error=next;}return error;},true);
    }
    void Close(std::uint64_t handle) override {
        Call([&]()->std::int64_t{auto file=files_.find(handle);if(file==files_.end())return -9;file->second.stream.Close();files_.erase(file);return 0;},true);
    }
    ExternalStats Stats()const override{std::lock_guard<std::mutex> lock(statsMutex_);return stats_;}
};
}
std::shared_ptr<ExternalStorage> CreateRemovableStorage(){return std::make_shared<BrokerStorage>(std::wstring{},true);}
#ifdef MOCO_LKL_CONSOLE_PROBE
std::shared_ptr<ExternalStorage> CreateExternalStorageFixture(const std::wstring& path,bool writable){return std::make_shared<BrokerStorage>(path,writable);}
#endif
} }
