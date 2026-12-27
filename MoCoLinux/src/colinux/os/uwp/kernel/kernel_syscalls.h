/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "../user/user_syscalls.h"
#include "../user/native_service_gate.h"
#include "../user/native_process_state.h"
#include "elf_exec.h"
#include "host_network.h"
#include "host_audio.h"
#include "host_alsa.h"
#include "host_drm.h"
#include <array>
#include <deque>
#include <vector>
#include <map>
#include <functional>
namespace moco { namespace uwp { namespace kernel {
// An active LKL kernel is required for this object's entire lifetime.
// Native-process tables can share through CLONE_FILES and include console transports.
class KernelSyscalls final : public UserSyscallBackend {
public:
    explicit KernelSyscalls(UserDevices* devices = nullptr);
    ~KernelSyscalls();
    KernelSyscalls(const KernelSyscalls&) = delete;
    KernelSyscalls& operator=(const KernelSyscalls&) = delete;
    bool Invoke(const X64SyscallFrame&, UserAddressSpace&, std::int64_t&) override;
    std::uint64_t Calls() const { NativeServicesLock lock(NativeServicesMutex());return calls_; }
    bool ExecPending() const override { NativeServicesLock lock(NativeServicesMutex());return pending_ != nullptr; }
    bool TakeExecImage(std::vector<unsigned char>& bytes, std::vector<std::uint64_t>& sites, NativeElfArguments& args) override {
        NativeServicesLock lock(NativeServicesMutex());
        if (!pending_) return false;
        bytes=std::move(pending_->bytes); sites=std::move(pending_->sites); args=std::move(pending_->arguments);
        pending_.reset(); return true;
    }
    std::int64_t CommitExec() override;
    const void* ExecBackendKind() const override {static const char kind=0;return &kind;}
    void AdoptExec(UserSyscallBackend&) noexcept override;
    std::shared_ptr<const NativeProcFiles> ProcFiles(bool) override;
    std::shared_ptr<UserMappedFile> PinProcFile(const std::string&) override;
    NativeProcessState* ProcessState() override { return &process_; }
    void SetCooperative(bool enabled) override { NativeServicesLock lock(NativeServicesMutex());cooperative_=enabled; }
    bool IoPending() const override { NativeServicesLock lock(NativeServicesMutex());return ioPending_; }
    bool IoReady() override;
    bool LifecycleReady() const override;
    void ServiceLifecycle(UserAddressSpace&) override;
    std::int64_t ReadClock(std::int32_t,std::int64_t&,std::int64_t&) override;
    std::int64_t InterruptIo(const X64SyscallFrame&,UserAddressSpace&,bool&) override;
    void CancelIo() override { NativeServicesLock lock(NativeServicesMutex());
        ioPending_=ioPoll_=retryPoll_=ioTimer_=retryTimer_=false; interestCount_=0;
        ipcWaiting_=ipcMqWaiting_=false;
        ReleaseIoPin();
    }
    void ResumeIo() override { NativeServicesLock lock(NativeServicesMutex()); retryPoll_=ioPoll_; retryTimer_=ioTimer_; ioPending_=false; }
    // Copy ownership, or share CLONE_FILES (0x400) / CLONE_FS (0x200) resources.
    // Open descriptions remain shared; no CPU scheduling/cwd switch is performed.
    std::unique_ptr<KernelSyscalls> CloneForFork(std::uint32_t pid, std::int64_t& error, std::uint64_t flags=0);
    std::unique_ptr<UserSyscallBackend> CloneProcess(std::uint32_t pid, std::int64_t& error, std::uint64_t flags=0) override { return CloneForFork(pid,error,flags); }
    std::unique_ptr<ExecImage> TakeExec() { NativeServicesLock lock(NativeServicesMutex());return std::move(pending_); }
private:
    struct ThreadNotification {std::int64_t token=0;~ThreadNotification();void Deliver(int);};
    struct MqueueState {std::uint32_t owner=0;int signal=0,notify=0;std::uint64_t value=0;std::shared_ptr<ThreadNotification> thread;};
    struct IpcState {
        std::uint64_t epoch=0;
        std::map<int,std::pair<std::uint32_t,std::uint32_t>> shmPids,msgPids;
        std::map<std::pair<int,unsigned>,std::uint32_t> semPids;
        std::map<std::pair<std::uint64_t,std::uint64_t>,std::weak_ptr<MqueueState>> queues;
    };
    struct IpcNamespace {std::int64_t handle=0;std::uint64_t id=0;IpcState state;~IpcNamespace();static std::shared_ptr<IpcNamespace> Root();static std::shared_ptr<IpcNamespace> Create(std::int64_t&);};
    struct IpcScope {std::shared_ptr<IpcNamespace> target;std::int64_t previous=0,error=0;explicit IpcScope(const std::shared_ptr<IpcNamespace>&);~IpcScope();};
    struct IpcAttachment {int id=0;std::uint64_t address=0,size=0;bool readonly=false;std::shared_ptr<IpcNamespace> space;};
    struct IpcVm {std::uint32_t pid=0;std::vector<IpcAttachment> attachments;~IpcVm();};
    struct IpcUndo {std::uint32_t pid=0;std::shared_ptr<IpcNamespace> space;std::map<std::pair<int,unsigned>,int> values;~IpcUndo();};
    std::shared_ptr<IpcNamespace> ipcSpace_;
    IpcState& Ipc();
    std::int64_t EnterIpc(const std::shared_ptr<IpcNamespace>&);
    bool IpcNamespacePath(const X64SyscallFrame&,UserAddressSpace&,std::int64_t&);
    std::shared_ptr<IpcVm> ipcVm_=std::make_shared<IpcVm>();
    std::shared_ptr<IpcUndo> ipcUndo_=std::make_shared<IpcUndo>();
    bool ipcWaiting_=false,ipcMqWaiting_=false;
    unsigned ipcWaitKind_=0,ipcWaitSem_=0;
    int ipcWaitId_=0;
    std::uint64_t ipcEpoch_=0,ipcDeadline_=UINT64_MAX;
    std::array<std::int64_t,2> ipcMqTarget_{};
    bool IpcCall(const X64SyscallFrame&,UserAddressSpace&,std::int64_t&);
    void WaitIpc(unsigned,int,unsigned=0);
    std::int64_t CloneIpc(KernelSyscalls&,std::uint64_t);
    void CloseMqueue(const std::shared_ptr<MqueueState>&);
    struct SignalDescription {
        std::int64_t anchor=-1;
        std::uint64_t mask=0;
        bool asserted=false;
        ~SignalDescription();
    };
    struct DescriptorIdentity { std::uint32_t procPid=0;bool memfd=false,inotify=false; std::uint32_t seals=1; bool netlink=false;std::shared_ptr<IpcNamespace> ipcNamespace;std::shared_ptr<MqueueState> mqueue; std::shared_ptr<SignalDescription> signal; std::shared_ptr<HostSocket> network; std::shared_ptr<HostPcm> audio; std::shared_ptr<AlsaPcm> alsa;
        std::shared_ptr<DrmFile> drm;
        bool HostIo() const {return network || audio || alsa || drm;}
        std::uint32_t PollHost(std::uint32_t events) {return drm?drm->Poll(events):alsa?alsa->Poll(events):network?network->Poll(events):audio?audio->Poll(events):0;}
    };
    static std::vector<std::weak_ptr<SignalDescription>>& SignalRegistry();
    std::int64_t SyncSignalFiles();
    bool Notifications(const X64SyscallFrame&,UserAddressSpace&,std::int64_t&);
    static void PumpTerminalSignals();
    std::int64_t CheckTtyAccess(std::int64_t fd,std::int32_t slot,bool reading,bool force);
    struct EpollWatch {
        std::int32_t slot=-1;
        std::int64_t anchor=-1;
        std::weak_ptr<DescriptorIdentity> identity;
        bool host=false,disabled=false;
        std::uint32_t hostEvents=0,observed=0;
        std::uint64_t hostData=0;
        ~EpollWatch();
    };
    struct EpollState {
        std::int64_t control=-1;
        std::vector<std::unique_ptr<EpollWatch>> watches;
        bool hostTurn=false;std::size_t hostCursor=0;
        ~EpollState();
    };
    struct FileTable {
        FileTable() { descriptors.fill(-1); }
        std::array<std::int64_t,64> descriptors;
        std::array<bool,64> closeOnExec{};
        std::array<std::shared_ptr<std::size_t>,64> offsets{};
        std::array<std::shared_ptr<DescriptorIdentity>,64> identities{};
        std::array<std::shared_ptr<EpollState>,64> epolls{};
        ~FileTable();
    };
    std::shared_ptr<const NativeProcFiles> procFiles_;
    bool ProcMagic(const X64SyscallFrame&,UserAddressSpace&,std::int64_t&);
    std::uint32_t ProcRequest(const X64SyscallFrame&,UserAddressSpace&,std::string* resolved=nullptr);
    std::shared_ptr<FileTable> files_=std::make_shared<FileTable>();
    std::shared_ptr<FileTable> CopyFiles(std::int64_t& error);
    static std::vector<std::weak_ptr<EpollState>>& EpollRegistry();
    static void CleanEpoll();
    bool Alsa(const X64SyscallFrame&,UserAddressSpace&,std::int64_t&);
    bool Audio(const X64SyscallFrame&,UserAddressSpace&,std::int64_t&);
    bool Drm(const X64SyscallFrame&,UserAddressSpace&,std::int64_t&);
    bool Network(const X64SyscallFrame&,UserAddressSpace&,std::int64_t&);
    std::int64_t InstallNetwork(const std::shared_ptr<HostSocket>&,bool);
    std::int64_t WaitNetwork(std::int32_t,std::int16_t,const std::shared_ptr<HostSocket>&,bool=false);
    bool HostEpollControl(const X64SyscallFrame&,UserAddressSpace&,const std::shared_ptr<EpollState>&,std::int64_t&);
    std::int64_t HostEvents(EpollState&,unsigned char*,std::size_t,bool);
    void RefreshHostEdges(const std::shared_ptr<DescriptorIdentity>&,std::uint32_t=0);
    bool networkWait_=false;
    struct ReadTarget { std::uint64_t address,length; };
    struct TtyReadState {
        std::vector<ReadTarget> targets;
        std::vector<unsigned char> bytes;
        std::array<unsigned char,36> mode{};
        std::size_t used=0,minimum=0;
        std::uint64_t interval=0,deadline=UINT64_MAX;
    };
    std::unique_ptr<TtyReadState> ttyRead_;
    struct ReceiveHeader {
        std::uint64_t name;std::uint32_t nameLength,pad;
        std::uint64_t vectors,count,control,controlLength;std::uint32_t flags,pad2;
    };
    struct ReceiveShape {
        std::vector<ReadTarget> targets;
        std::uint64_t headerAddress=0,name=0,lengthPointer=0;
        std::uint32_t nameCapacity=0;
        ReceiveHeader header{};
    };
    struct ReceiveMeta {
        std::array<unsigned char,128> name{};
        std::uint32_t nameLength=0,flags=0;
        bool boundary=false;
    };
    struct ReceiveState {
        ReceiveShape shape;ReceiveMeta meta;
        std::vector<unsigned char> bytes;
        std::size_t used=0;
        bool peek=false,discard=false;
        std::uint64_t deadline=UINT64_MAX;
    };
    std::unique_ptr<ReceiveState> receiveAll_;
    bool ReceiveAll(std::int32_t,std::int64_t,unsigned,unsigned char*,std::size_t,const ReceiveShape&,ReceiveMeta&,
        const std::function<std::int64_t(unsigned char*,std::size_t,unsigned,ReceiveMeta&)>&,std::int64_t&);
    std::int64_t CompleteReceive(UserAddressSpace&);
    bool TerminalRead(std::int64_t,std::int32_t,const std::vector<ReadTarget>&,UserAddressSpace&,std::int64_t&);
    std::int64_t CompleteTerminalRead(UserAddressSpace&);
    struct TransferFile {
        std::int64_t key=0, anchor=-1;
        std::shared_ptr<DescriptorIdentity> identity;
        std::shared_ptr<EpollState> epoll;
        std::shared_ptr<std::size_t> offset;
        ~TransferFile();
    };
    static std::vector<std::unique_ptr<TransferFile>>& Transfers();
    static void CleanTransfers();
    std::int64_t TrackTransfer(std::int32_t slot);
    std::int64_t Message(const X64SyscallFrame&,UserAddressSpace&);
    struct IoInterest { std::int32_t slot; std::int16_t events; };
    std::array<IoInterest,64> interests_{};
    std::size_t interestCount_=0;
    bool cooperative_=false, ioPending_=false, ioPoll_=false, retryPoll_=false;
    std::int64_t pinnedFd_=-1;
    std::int32_t pinnedSlot_=-1;
    std::uint64_t activeSyscall_=0,pinnedSyscall_=0;
    std::shared_ptr<DescriptorIdentity> pinnedIdentity_;
    std::shared_ptr<EpollState> pinnedEpoll_;
    std::int64_t PinIo(std::int32_t slot,std::int64_t fd);
    std::int64_t IoDescriptor(std::int32_t slot) const;
    void ReleaseIoPin();
    bool ioTimer_=false, retryTimer_=false;
    std::uint64_t timerSyscall_=0;
    std::int32_t timerClock_=-1;
    std::array<std::int64_t,2> timerTarget_{};
    std::int64_t timerError_=0;
    bool TimerReady();
    std::int64_t FlushExternalStorage();
    std::uint64_t ioDeadline_=UINT64_MAX;
    void WaitForIo(std::int32_t slot, std::int16_t events);
    std::int64_t IoCall(std::int64_t number, std::int64_t fd, std::int64_t buffer,
        std::int64_t count, std::int32_t slot, std::int16_t events,
        std::int64_t d=0, std::int64_t e=0, std::int64_t f=0);
    std::int64_t ContextCall(std::int64_t number, std::int64_t a = 0, std::int64_t b = 0,
        std::int64_t c = 0, std::int64_t d = 0);
    struct FsContext {
        std::int64_t directory=-1;
        std::uint32_t mask=022;
        ~FsContext();
    };
    std::shared_ptr<FsContext> fs_=std::make_shared<FsContext>();
    void PumpInput();
    std::int64_t Call(std::int64_t number, std::int64_t a = 0, std::int64_t b = 0,
        std::int64_t c = 0, std::int64_t d = 0, std::int64_t e = 0, std::int64_t f = 0);
    std::uint64_t calls_ = 0;
    std::unique_ptr<ExecImage> pending_;
    UserDevices* devices_;
    NativeProcessState process_;
    struct InputEvent { std::int64_t seconds, microseconds; std::uint16_t type, code; std::int32_t value; };
    static_assert(sizeof(InputEvent) == 24, "Linux x86-64 input_event ABI");
    struct InputDescription {
        bool consoleReadNonblocking = false;
        std::deque<InputEvent> events;
    };
    std::shared_ptr<InputDescription> input_ = std::make_shared<InputDescription>();
};
} } }
