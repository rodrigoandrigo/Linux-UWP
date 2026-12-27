/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <winsock2.h>
#include <ws2tcpip.h>
#include "host_network.h"
#include "../user/diagnostic_log.h"
#include <atomic>
#include <algorithm>
#include <cstring>
#include <deque>
#include <string>
#include <new>
#pragma comment(lib,"Ws2_32.lib")
namespace moco { namespace uwp { namespace kernel {
namespace {
int LinuxError(int error) {
    switch(error) {
    case 0:return 0;case WSAEINTR:return 4;case WSAEBADF:return 9;case WSAEACCES:return 13;
    case WSAEFAULT:return 14;case WSAEINVAL:return 22;case WSAEMFILE:return 24;
    case WSAEWOULDBLOCK:return 11;case WSAEINPROGRESS:return 115;case WSAEALREADY:return 114;
    case WSAENOTSOCK:return 88;case WSAEDESTADDRREQ:return 89;case WSAEMSGSIZE:return 90;
    case WSAEPROTOTYPE:return 91;case WSAENOPROTOOPT:return 92;case WSAEPROTONOSUPPORT:return 93;
    case WSAESOCKTNOSUPPORT:return 94;case WSAEOPNOTSUPP:return 95;case WSAEAFNOSUPPORT:return 97;
    case WSAEADDRINUSE:return 98;case WSAEADDRNOTAVAIL:return 99;case WSAENETDOWN:return 100;
    case WSAENETUNREACH:return 101;case WSAENETRESET:return 102;case WSAECONNABORTED:return 103;
    case WSAECONNRESET:return 104;case WSAENOBUFS:return 105;case WSAEISCONN:return 106;
    case WSAENOTCONN:return 107;case WSAESHUTDOWN:return 32;case WSAETIMEDOUT:return 110;
    case WSAECONNREFUSED:return 111;case WSAEHOSTDOWN:return 112;case WSAEHOSTUNREACH:return 113;
    case WSA_OPERATION_ABORTED:return 125;case WSANOTINITIALISED:return 100;default:return 5;
    }
}
std::int64_t Failed() {return -LinuxError(WSAGetLastError());}
struct WinsockRuntime {
    int error;WinsockRuntime(){WSADATA data{};error=WSAStartup(MAKEWORD(2,2),&data);}
    ~WinsockRuntime(){if(!error)WSACleanup();}
};
int Runtime() {static WinsockRuntime runtime;return runtime.error;}
std::atomic<unsigned> sockets{0},queries{0};
bool Reserve(std::atomic<unsigned>& count,unsigned limit) {
    auto value=count.load();while(value<limit)if(count.compare_exchange_weak(value,value+1))return true;return false;
}
int WindowsFamily(int family) {return family==2?AF_INET:family==10?AF_INET6:AF_UNSPEC;}
bool AddressIn(const HostAddress& in,sockaddr_storage& out,int& size,bool unspecified=false) {
    if(in.size<2)return false;std::uint16_t family=0;std::memcpy(&family,in.bytes.data(),2);
    if(!family && unspecified) {out={};out.ss_family=AF_UNSPEC;size=sizeof(sockaddr);return true;}
    size=family==2?16:family==10?28:0;if(!size || in.size<static_cast<unsigned>(size))return false;
    out={};std::memcpy(&out,in.bytes.data(),size);out.ss_family=static_cast<ADDRESS_FAMILY>(WindowsFamily(family));return true;
}
bool AddressOut(const sockaddr_storage& in,HostAddress& out) {
    std::uint16_t family=in.ss_family==AF_INET?2:in.ss_family==AF_INET6?10:0;
    if(!family)return false;out={};out.size=family==2?16:28;std::memcpy(out.bytes.data(),&in,out.size);std::memcpy(out.bytes.data(),&family,2);return true;
}
bool Resolver(const HostAddress& address) {
    return address.size>=16 && address.bytes[0]==2 && address.bytes[1]==0 && address.bytes[2]==0 && address.bytes[3]==53 &&
        address.bytes[4]==127 && address.bytes[5]==0 && address.bytes[6]==0 && address.bytes[7]==53;
}
struct DnsJob {
    struct Context:OVERLAPPED {std::shared_ptr<DnsJob> owner;};
    Context context{};PADDRINFOEXW addresses=nullptr;HANDLE cancel=nullptr;
    std::atomic<bool> done{false};DWORD error=0;std::uint16_t type=0;
    std::wstring name;std::vector<unsigned char> question;HostAddress remote;
    ~DnsJob(){if(addresses)FreeAddrInfoExW(addresses);}
    void Cancel() {if(!done.load(std::memory_order_acquire) && cancel)GetAddrInfoExCancel(&cancel);}
    static void CALLBACK Complete(DWORD error,DWORD,OVERLAPPED* overlapped) {
        auto* context=static_cast<Context*>(overlapped);auto owner=context->owner;if(!owner)return;
        owner->error=error;owner->done.store(true,std::memory_order_release);--queries;context->owner.reset();
    }
    static std::shared_ptr<DnsJob> Start(const unsigned char* data,std::size_t size,const HostAddress& remote,std::int64_t& error) {
        error=-22;if(size<17 || size>4096 || (data[2]&0xf8) || data[4] || data[5]!=1)return nullptr;
        std::size_t at=12;std::wstring name;
        while(at<size && data[at]) {
            const auto length=data[at++];if(length>63 || length>size-at || name.size()+length+1>254)return nullptr;
            for(unsigned i=0;i<length;++i) {const auto c=data[at++];if(c<=32 || c>=127)return nullptr;name+=wchar_t(c);}name+=L'.';
        }
        if(name.empty() || at>=size || size-++at<4 || data[at] || (data[at+1]!=1 && data[at+1]!=28) || data[at+2] || data[at+3]!=1)return nullptr;
        const auto type=static_cast<std::uint16_t>(data[at+1]);at+=4;
        if(!Reserve(queries,16)){error=-105;return nullptr;}
        std::shared_ptr<DnsJob> job;
        try {job=std::make_shared<DnsJob>();job->name=name;job->type=type;job->remote=remote;job->question.assign(data,data+at);job->context.owner=job;}
        catch(...) {--queries;throw;}
        ADDRINFOEXW hints{};hints.ai_family=AF_UNSPEC;hints.ai_socktype=SOCK_STREAM;
        timeval timeout{3,0};
        const auto result=GetAddrInfoExW(job->name.c_str(),nullptr,NS_DNS,nullptr,&hints,&job->addresses,&timeout,&job->context,&Complete,&job->cancel);
        if(result!=WSA_IO_PENDING)Complete(static_cast<DWORD>(result),0,&job->context);
        diagnostics::Emit("network","DNS query submitted to Windows resolver; type="+std::to_string(type));
        error=0;return job;
    }
    std::vector<unsigned char> Reply(bool tcp) const {
        auto bytes=question;bytes[2]=static_cast<unsigned char>(0x80|(bytes[2]&1));bytes[3]=0x80;
        for(unsigned i=6;i<12;++i)bytes[i]=0;
        if(error) {bytes[3]|=error==WSAHOST_NOT_FOUND?3:error==WSANO_DATA?0:2;return bytes;}
        std::vector<std::vector<unsigned char>> seen;unsigned answers=0;
        for(auto* at=addresses;at && answers<64;at=at->ai_next) {
            const unsigned char* address=nullptr;std::size_t length=0;
            if(type==1 && at->ai_family==AF_INET) {address=reinterpret_cast<const unsigned char*>(&reinterpret_cast<sockaddr_in*>(at->ai_addr)->sin_addr);length=4;}
            if(type==28 && at->ai_family==AF_INET6) {address=reinterpret_cast<const unsigned char*>(&reinterpret_cast<sockaddr_in6*>(at->ai_addr)->sin6_addr);length=16;}
            if(!address)continue;std::vector<unsigned char> value(address,address+length);
            if(std::find(seen.begin(),seen.end(),value)!=seen.end())continue;seen.push_back(value);
            if(bytes.size()+12+length>(tcp?4096u:512u)) {bytes[2]|=2;break;}
            const unsigned char header[]={0xc0,0x0c,0,static_cast<unsigned char>(type),0,1,0,0,0,0,0,static_cast<unsigned char>(length)};
            bytes.insert(bytes.end(),header,header+sizeof header);bytes.insert(bytes.end(),address,address+length);++answers;
        }
        bytes[6]=static_cast<unsigned char>(answers>>8);bytes[7]=static_cast<unsigned char>(answers);return bytes;
    }
};
}
struct HostSocket::Impl {
    SOCKET handle=INVALID_SOCKET;bool connecting=false,connected=false,listening=false,eof=false,shutWrite=false,dnsTcp=false,dnsConnected=false;
    int connectError=0,socketError=0,lastNativeError=0;HostAddress peer;
    std::deque<std::shared_ptr<DnsJob>> jobs;
    std::vector<unsigned char> dnsInput,dnsOutput;std::size_t dnsRead=0;
    // Shared by dup/fork aliases through HostSocket, like a socket receive queue.
    std::vector<unsigned char> lookahead;bool fillingPeek=false;int peekError=0;
    Impl(){++sockets;}
    ~Impl(){for(const auto& job:jobs)job->Cancel();if(handle!=INVALID_SOCKET)closesocket(handle);--sockets;}
    void ProbeConnect() {
        if(!connecting)return;WSAPOLLFD fd{handle,POLLWRNORM,0};if(WSAPoll(&fd,1,0)<=0 || !fd.revents)return;
        int error=0,length=sizeof error;if(getsockopt(handle,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&error),&length))error=WSAGetLastError();
        lastNativeError=connectError=socketError=LinuxError(error);connecting=false;connected=error==0;
    }
    std::int64_t BindResolver(int family) {
        sockaddr_storage local{};int length=sizeof local;
        if(!getsockname(handle,reinterpret_cast<sockaddr*>(&local),&length))return 0;
        local={};local.ss_family=static_cast<ADDRESS_FAMILY>(WindowsFamily(family));
        return bind(handle,reinterpret_cast<const sockaddr*>(&local),family==2?16:28)?Failed():0;
    }
};
HostSocket::HostSocket(std::unique_ptr<Impl> value):impl_(std::move(value)){}
HostSocket::~HostSocket()=default;
std::shared_ptr<HostSocket> HostSocket::Create(int domain,int type,int protocol,std::int64_t& error) {
    error=-97;if(domain!=2 && domain!=10)return nullptr;
    error=-94;if(type!=1 && type!=2)return nullptr;
    error=-93;if(protocol && protocol!=(type==1?6:17))return nullptr;
    error=-LinuxError(Runtime());if(error)return nullptr;
    if(sockets.load()>=256){error=-23;return nullptr;}
    auto impl=std::make_unique<Impl>();impl->handle=socket(WindowsFamily(domain),type,type==1?IPPROTO_TCP:IPPROTO_UDP);
    if(impl->handle==INVALID_SOCKET) {error=Failed();return nullptr;}
    u_long enabled=1;if(ioctlsocket(impl->handle,FIONBIO,&enabled)) {error=Failed();return nullptr;}
    if(domain==10){DWORD only=0;if(setsockopt(impl->handle,IPPROTO_IPV6,IPV6_V6ONLY,reinterpret_cast<const char*>(&only),sizeof only)){error=Failed();return nullptr;}}
    auto result=std::shared_ptr<HostSocket>(new HostSocket(std::move(impl)));result->domain=domain;result->type=type;result->protocol=type==1?6:17;error=0;return result;
}
std::int64_t HostSocket::Bind(const HostAddress& address) {
    sockaddr_storage native{};int size=0;if(!AddressIn(address,native,size) || native.ss_family!=WindowsFamily(domain))return -97;
    return bind(impl_->handle,reinterpret_cast<const sockaddr*>(&native),size)?Failed():0;
}
std::int64_t HostSocket::Connect(const HostAddress& address,bool retry) {
    if(retry){impl_->ProbeConnect();return impl_->connecting?-11:impl_->connectError?-impl_->connectError:0;}
    if(type==1 && impl_->connected)return -106;
    if(impl_->connecting)return -114;
    if(Resolver(address)) {const auto error=impl_->BindResolver(domain);if(error)return error;impl_->dnsTcp=type==1;impl_->dnsConnected=true;impl_->connected=true;impl_->peer=address;return 0;}
    sockaddr_storage native{};int size=0;if(!AddressIn(address,native,size,type==2))return -97;
    impl_->lastNativeError=impl_->connectError=impl_->socketError=0;
    const auto result=connect(impl_->handle,reinterpret_cast<const sockaddr*>(&native),size);
    if(!result) {impl_->dnsConnected=false;impl_->connected=native.ss_family!=AF_UNSPEC;impl_->peer=address;return 0;}
    const auto error=WSAGetLastError();if(error==WSAEWOULDBLOCK || error==WSAEINPROGRESS) {impl_->connecting=true;impl_->peer=address;return -115;}
    return -LinuxError(error);
}
std::int64_t HostSocket::Listen(int backlog) {
    if(type!=1)return -95;if(listen(impl_->handle,backlog))return Failed();impl_->listening=true;return 0;
}
std::shared_ptr<HostSocket> HostSocket::Accept(HostAddress& address,std::int64_t& error) {
    error=-22;if(!impl_->listening)return nullptr;if(sockets.load()>=256){error=-23;return nullptr;}
    auto impl=std::make_unique<Impl>();sockaddr_storage remote{};int size=sizeof remote;
    impl->handle=accept(impl_->handle,reinterpret_cast<sockaddr*>(&remote),&size);
    if(impl->handle==INVALID_SOCKET){error=Failed();return nullptr;}
    u_long enabled=1;if(ioctlsocket(impl->handle,FIONBIO,&enabled)){error=Failed();return nullptr;}
    if(!AddressOut(remote,address)){error=-97;return nullptr;}
    impl->connected=true;impl->peer=address;auto result=std::shared_ptr<HostSocket>(new HostSocket(std::move(impl)));
    result->domain=domain;result->type=type;result->protocol=protocol;result->receiveTimeout=receiveTimeout;result->sendTimeout=sendTimeout;error=0;return result;
}
std::int64_t HostSocket::Shutdown(int how) {
    if(how<0 || how>2)return -22;
    if(impl_->dnsTcp){if(how!=0)impl_->shutWrite=true;if(how!=1)impl_->eof=true;return 0;}
    if(shutdown(impl_->handle,how))return Failed();if(how!=0)impl_->shutWrite=true;if(how!=1)impl_->eof=true;return 0;
}
std::int64_t HostSocket::Name(bool peer,HostAddress& address) {
    if(peer && impl_->dnsConnected){address=impl_->peer;return 0;}
    sockaddr_storage native{};int size=sizeof native;
    const auto result=peer?getpeername(impl_->handle,reinterpret_cast<sockaddr*>(&native),&size):getsockname(impl_->handle,reinterpret_cast<sockaddr*>(&native),&size);
    if(result)return Failed();return AddressOut(native,address)?0:-97;
}
std::uint32_t HostSocket::Poll(std::uint32_t events) {
    impl_->ProbeConnect();std::uint32_t ready=0;
    if(impl_->dnsTcp) {ready=4|0x100;if(!impl_->dnsOutput.empty() || (!impl_->jobs.empty() && impl_->jobs.front()->done.load(std::memory_order_acquire)))ready|=1|0x40;}
    else if(type==1 && !impl_->connected && !impl_->connecting && !impl_->listening)ready=4|0x100|0x10;
    else {
        WSAPOLLFD fd{impl_->handle,static_cast<SHORT>(POLLRDNORM|POLLWRNORM),0};
        if(WSAPoll(&fd,1,0)<0)ready|=8;
        else {
            if(fd.revents&POLLRDNORM) {ready|=1|0x40;if(type==1 && impl_->connected){char byte=0;if(recv(impl_->handle,&byte,1,MSG_PEEK)==0)impl_->eof=true;}}
            if(fd.revents&POLLWRNORM)ready|=4|0x100;if(fd.revents&POLLERR)ready|=8;if(fd.revents&POLLHUP)ready|=0x10;if(fd.revents&POLLNVAL)ready|=0x20;
        }
    }
    if(!impl_->jobs.empty() && impl_->jobs.front()->done.load(std::memory_order_acquire))ready|=1|0x40;
    if(!impl_->lookahead.empty())ready|=1|0x40;
    if(impl_->peekError)ready|=8;
    if(impl_->eof)ready|=1|0x40|0x2000;if(impl_->socketError)ready|=8;
    return ready&(events|0x38);
}
std::int64_t HostSocket::Send(const unsigned char* data,std::size_t size,int flags,const HostAddress* remote) {
    if(flags&~0x4040)return -95;if(size>1024*1024)return -90;if(impl_->shutWrite)return -32;
    const auto* destination=remote?remote:impl_->dnsConnected?&impl_->peer:nullptr;
    if(impl_->dnsTcp) {
        if(size>65538-impl_->dnsInput.size())return -90;
        impl_->dnsInput.insert(impl_->dnsInput.end(),data,data+size);
        while(impl_->dnsInput.size()>=2) {
            const auto length=std::size_t(impl_->dnsInput[0])*256+impl_->dnsInput[1];if(length>4096)return -90;if(impl_->dnsInput.size()<length+2)break;
            std::int64_t error=0;auto job=DnsJob::Start(impl_->dnsInput.data()+2,length,impl_->peer,error);if(!job)return error;
            impl_->jobs.push_back(job);impl_->dnsInput.erase(impl_->dnsInput.begin(),impl_->dnsInput.begin()+length+2);
        }
        return static_cast<std::int64_t>(size);
    }
    if(type==2 && destination && Resolver(*destination)) {
        if(impl_->jobs.size()>=8)return -105;
        const auto bound=impl_->BindResolver(domain);if(bound)return bound;
        std::int64_t error=0;auto job=DnsJob::Start(data,size,*destination,error);if(!job)return error;impl_->jobs.push_back(job);return static_cast<std::int64_t>(size);
    }
    sockaddr_storage native{};int length=0;
    if(remote && !AddressIn(*remote,native,length))return -97;
    const auto result=remote?sendto(impl_->handle,reinterpret_cast<const char*>(data),static_cast<int>(size),0,reinterpret_cast<const sockaddr*>(&native),length):send(impl_->handle,reinterpret_cast<const char*>(data),static_cast<int>(size),0);
    return result==SOCKET_ERROR?Failed():result;
}
std::int64_t HostSocket::Receive(unsigned char* data,std::size_t size,int flags,HostAddress& remote,std::uint32_t& messageFlags) {
    if(flags&~0x62)return -95;messageFlags=0;
    if(!impl_->fillingPeek && !impl_->lookahead.empty()) {
        const auto n=(std::min)(size,impl_->lookahead.size());if(n)std::memcpy(data,impl_->lookahead.data(),n);
        if(!(flags&2))impl_->lookahead.erase(impl_->lookahead.begin(),impl_->lookahead.begin()+n);
        Name(true,remote);return static_cast<std::int64_t>(n);
    }
    if(!impl_->fillingPeek && impl_->peekError){const auto error=impl_->peekError;impl_->peekError=0;return error;}
    if(impl_->dnsTcp) {
        if(impl_->dnsOutput.empty()) {
            if(impl_->jobs.empty() || !impl_->jobs.front()->done.load(std::memory_order_acquire))return impl_->eof?0:-11;
            auto reply=impl_->jobs.front()->Reply(true);impl_->jobs.pop_front();impl_->dnsOutput={static_cast<unsigned char>(reply.size()>>8),static_cast<unsigned char>(reply.size())};impl_->dnsOutput.insert(impl_->dnsOutput.end(),reply.begin(),reply.end());impl_->dnsRead=0;
        }
        const auto count=(std::min)(size,impl_->dnsOutput.size()-impl_->dnsRead);if(count)std::memcpy(data,impl_->dnsOutput.data()+impl_->dnsRead,count);
        if(!(flags&2)) {impl_->dnsRead+=count;if(impl_->dnsRead==impl_->dnsOutput.size()){impl_->dnsOutput.clear();impl_->dnsRead=0;}}
        remote=impl_->peer;return static_cast<std::int64_t>(count);
    }
    if(!impl_->jobs.empty() && impl_->jobs.front()->done.load(std::memory_order_acquire)) {
        const auto job=impl_->jobs.front();auto reply=job->Reply(false);const auto count=(std::min)(size,reply.size());if(count)std::memcpy(data,reply.data(),count);remote=job->remote;
        if(count<reply.size())messageFlags|=0x20;if(!(flags&2))impl_->jobs.pop_front();return static_cast<std::int64_t>((flags&0x20)?reply.size():count);
    }
    sockaddr_storage native{};int length=sizeof native;u_long available=0;ioctlsocket(impl_->handle,FIONREAD,&available);
    WSABUF buffer{static_cast<ULONG>(size),reinterpret_cast<char*>(data)};DWORD received=0,actualFlags=(flags&2)?MSG_PEEK:0;
    const auto result=type==1?WSARecv(impl_->handle,&buffer,1,&received,&actualFlags,nullptr,nullptr):WSARecvFrom(impl_->handle,&buffer,1,&received,&actualFlags,reinterpret_cast<sockaddr*>(&native),&length,nullptr,nullptr);
    if(result==SOCKET_ERROR) {const auto error=WSAGetLastError();if(type==1 && error==WSAESHUTDOWN){impl_->eof=true;return 0;}if(type==2 && error==WSAECONNRESET)return -111;if(error!=WSAEMSGSIZE || type!=2)return -LinuxError(error);received=static_cast<DWORD>(size);messageFlags|=0x20;}
    if(type==2 && available>size)messageFlags|=0x20;
    if(type==1 && !received)impl_->eof=true;
    if(type==2 && length>0 && !AddressOut(native,remote))return -97;
    if(type==1 && !remote.size) {const auto error=Name(true,remote);if(error && received)return error;}
    return type==2 && (flags&0x20)?(std::max)(static_cast<std::int64_t>(available),static_cast<std::int64_t>(received)):received;
}
std::int64_t HostSocket::PeekAll(unsigned char* data,std::size_t size,int flags,HostAddress& remote,std::uint32_t& messageFlags) {
    if(type!=1 || !size || (flags&~0x62))return Receive(data,size,flags,remote,messageFlags);
    // Winsock cannot report FIN behind still-peeked bytes reliably. Read ahead
    // into the existing socket object, retaining bytes for every later reader.
    impl_->lookahead.reserve(size);std::array<unsigned char,65536> chunk{};
    while(impl_->lookahead.size()<size && !impl_->eof && !impl_->peekError) {
        struct PeekGuard {bool& value;explicit PeekGuard(bool& v):value(v){value=true;}~PeekGuard(){value=false;}} guard(impl_->fillingPeek);
        const auto n=Receive(chunk.data(),(std::min)(chunk.size(),size-impl_->lookahead.size()),flags&~2,remote,messageFlags);
        impl_->fillingPeek=false;
        if(n>0)impl_->lookahead.insert(impl_->lookahead.end(),chunk.begin(),chunk.begin()+static_cast<std::size_t>(n));
        else {if(n<0 && n!=-11)impl_->peekError=static_cast<int>(n);break;}
    }
    if(impl_->lookahead.empty())return impl_->peekError?impl_->peekError:impl_->eof?0:-11;
    return Receive(data,size,flags|2,remote,messageFlags);
}
std::int64_t HostSocket::Available(std::uint32_t& bytes) {
    if(impl_->dnsTcp && !impl_->dnsOutput.empty()){bytes=static_cast<std::uint32_t>(impl_->dnsOutput.size()-impl_->dnsRead+impl_->lookahead.size());return 0;}
    if(!impl_->jobs.empty() && impl_->jobs.front()->done.load(std::memory_order_acquire)){bytes=static_cast<std::uint32_t>(impl_->jobs.front()->Reply(impl_->dnsTcp).size()+(impl_->dnsTcp?2:0)+impl_->lookahead.size());return 0;}
    if(impl_->dnsTcp){bytes=static_cast<std::uint32_t>(impl_->lookahead.size());return 0;}
    u_long value=0;if(ioctlsocket(impl_->handle,FIONREAD,&value))return Failed();bytes=static_cast<std::uint32_t>((std::min)(std::uint64_t(value)+impl_->lookahead.size(),std::uint64_t(UINT32_MAX)));return 0;
}
namespace {
bool SocketOption(int level,int name,int& nativeLevel,int& nativeName) {
    if(level==1) {nativeLevel=SOL_SOCKET;switch(name) {case 2:nativeName=SO_REUSEADDR;break;case 3:nativeName=SO_TYPE;break;case 4:nativeName=SO_ERROR;break;case 6:nativeName=SO_BROADCAST;break;case 7:nativeName=SO_SNDBUF;break;case 8:nativeName=SO_RCVBUF;break;case 9:nativeName=SO_KEEPALIVE;break;case 10:nativeName=SO_OOBINLINE;break;case 13:nativeName=SO_LINGER;break;case 30:nativeName=SO_ACCEPTCONN;break;default:return false;}return true;}
    nativeLevel=level;
    if(level==6 && name==1){nativeName=TCP_NODELAY;return true;}
    if(level==41 && name==26){nativeName=IPV6_V6ONLY;return true;}
    if(level==0 && (name==1 || name==2)){nativeName=name==1?IP_TOS:IP_TTL;return true;}
    return false;
}
}
std::int64_t HostSocket::GetOption(int level,int name,std::vector<unsigned char>& value) {
    if(level==1 && (name==20 || name==21)) {const auto ticks=name==20?receiveTimeout:sendTimeout;const std::array<std::int64_t,2> timeout{static_cast<std::int64_t>(ticks/10000000),static_cast<std::int64_t>((ticks%10000000)/10)};value.resize(16);std::memcpy(value.data(),timeout.data(),16);return 0;}
    if(level==1 && (name==4 || name==38 || name==39)) {
        impl_->ProbeConnect();
        if(name==4 && !impl_->socketError && !impl_->dnsTcp){int error=0,size=4;if(getsockopt(impl_->handle,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&error),&size))return Failed();const auto mapped=LinuxError(error);if(mapped!=impl_->lastNativeError)impl_->socketError=mapped;impl_->lastNativeError=mapped;}
        const int result=name==4?impl_->socketError:name==38?protocol:domain;if(name==4)impl_->socketError=0;value.resize(4);std::memcpy(value.data(),&result,4);return 0;
    }
    int nativeLevel=0,nativeName=0;if(!SocketOption(level,name,nativeLevel,nativeName))return -92;
    if(name==13 && level==1) {linger data{};int size=sizeof data;if(getsockopt(impl_->handle,nativeLevel,nativeName,reinterpret_cast<char*>(&data),&size))return Failed();const std::array<std::int32_t,2> out{data.l_onoff,data.l_linger};value.resize(8);std::memcpy(value.data(),out.data(),8);return 0;}
    int data=0,size=4;if(getsockopt(impl_->handle,nativeLevel,nativeName,reinterpret_cast<char*>(&data),&size))return Failed();value.resize(4);std::memcpy(value.data(),&data,4);return 0;
}
std::int64_t HostSocket::SetOption(int level,int name,const std::vector<unsigned char>& value) {
    if(level==1 && (name==20 || name==21)) {if(value.size()<16)return -22;std::array<std::int64_t,2> timeout{};std::memcpy(timeout.data(),value.data(),16);if(timeout[0]<0 || timeout[1]<0 || timeout[1]>=1000000 || static_cast<std::uint64_t>(timeout[0])>(UINT64_MAX-static_cast<std::uint64_t>(timeout[1])*10)/10000000)return -22;const auto ticks=static_cast<std::uint64_t>(timeout[0])*10000000+static_cast<std::uint64_t>(timeout[1])*10;if(name==20)receiveTimeout=ticks;else sendTimeout=ticks;return 0;}
    int nativeLevel=0,nativeName=0;if(!SocketOption(level,name,nativeLevel,nativeName) || (level==1 && (name==3 || name==4 || name==30)))return -92;
    if(level==1 && name==13) {if(value.size()<8)return -22;std::array<std::int32_t,2> data{};std::memcpy(data.data(),value.data(),8);if(data[0]<0 || data[1]<0 || data[1]>65535)return -22;linger native{static_cast<u_short>(data[0]!=0),static_cast<u_short>(data[1])};return setsockopt(impl_->handle,nativeLevel,nativeName,reinterpret_cast<const char*>(&native),sizeof native)?Failed():0;}
    if(value.size()<4)return -22;int data=0;std::memcpy(&data,value.data(),4);return setsockopt(impl_->handle,nativeLevel,nativeName,reinterpret_cast<const char*>(&data),4)?Failed():0;
}
} } }
