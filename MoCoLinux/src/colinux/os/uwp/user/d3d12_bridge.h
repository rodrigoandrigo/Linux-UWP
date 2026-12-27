/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <map>
#include "bridge_vs.h"
#include "bridge_ps.h"
#include "bridge_cs.h"
#include "user_devices.h"
#pragma comment(lib,"d3d12.lib")
namespace moco {namespace uwp {
// Minimal synchronous transport: immutable-size BGRA render target, clear command,
// queue submission, explicit fence wait and staged presentation to existing UWP.
struct D12Request {std::uint32_t version,op,id,reserved;std::uint64_t fence;float color[4];};
static_assert(sizeof(D12Request)==40,"D12 ABI");
struct D12BufferRequest {std::uint32_t version,kind,id,stride;std::uint64_t data,size;};
struct D12Work {std::uint32_t version,kind,vertex,index,count,instances,first,startInstance;std::int32_t baseVertex;std::uint32_t x,y,z;std::uint64_t fence;};
static_assert(sizeof(D12BufferRequest)==32&&sizeof(D12Work)==56,"D12 buffer/work ABI");
struct D12Element {std::uint32_t semantic,index,format,offset;};
struct D12Layout {std::uint32_t version,count,topology,reserved;std::uint64_t elements;};
static_assert(sizeof(D12Element)==16&&sizeof(D12Layout)==24,"D12 layout ABI");
class D12Bridge {
 template<class T>using Ptr=Microsoft::WRL::ComPtr<T>;
 Ptr<ID3D12Device> device;Ptr<ID3D12CommandQueue> queue;Ptr<ID3D12CommandAllocator> allocator;Ptr<ID3D12GraphicsCommandList> list;Ptr<ID3D12Fence> fence;
 Ptr<ID3D12Resource> target,readback;Ptr<ID3D12DescriptorHeap> heap;std::uint64_t submitted=0;HANDLE event=nullptr;
 struct InputBuffer {Ptr<ID3D12Resource> resource;std::vector<unsigned char> bytes;unsigned kind,stride;};
 std::vector<D12Element> elements{{0,0,2,0}};unsigned topology=4;
 static unsigned FormatBytes(unsigned format){switch(format){case 2:return 16;case 6:return 12;case 16:case 10:return 8;case 41:case 28:case 34:return 4;default:return 0;}}
 unsigned Extent()const{unsigned extent=0;for(const auto& e:elements)extent=(std::max)(extent,e.offset+FormatBytes(e.format));return extent;}
 std::map<unsigned,InputBuffer> inputs;D12Work work{1,0,0,0,3,1,0,0,0,160,90,1,0};
 bool ValidWork(const D12Work& w){
 if(w.version!=1||w.kind>2)return false;
 if(w.kind==2)return w.x&&w.y&&w.z&&w.x<=65535&&w.y<=65535&&w.z<=65535&&std::uint64_t(w.x)*w.y*w.z<=65536;
 if(!w.count||!w.instances||std::uint64_t(w.count)*w.instances>1048576||w.first>UINT_MAX-w.count||w.startInstance>UINT_MAX-w.instances)return false;
 const auto vb=inputs.find(w.vertex);if(w.vertex&&(vb==inputs.end()||vb->second.kind!=1||vb->second.stride<Extent()))return false;
 if(!elements.empty()&&!shaders[0].empty()&&!w.vertex)return false;
 if(w.kind==0)return !w.index&&!w.baseVertex&&(!w.vertex||std::uint64_t(w.first)+w.count<=vb->second.bytes.size()/vb->second.stride);
 const auto ib=inputs.find(w.index);if(!w.vertex||ib==inputs.end()||ib->second.kind<2)return false;
 const unsigned width=ib->second.kind==2?2:4;if(std::uint64_t(w.first)+w.count>ib->second.bytes.size()/width)return false;
 for(unsigned i=0;i<w.count;++i){std::uint32_t index=0;std::memcpy(&index,ib->second.bytes.data()+(std::size_t(w.first)+i)*width,width);const auto adjusted=std::int64_t(index)+w.baseVertex;if(adjusted<0||std::uint64_t(adjusted)>=vb->second.bytes.size()/vb->second.stride)return false;}return true;
 }
 std::vector<unsigned char> shaders[3];
 Ptr<ID3D12RootSignature> root;Ptr<ID3D12PipelineState> drawPso,computePso;Ptr<ID3D12Resource> computeBuffer;bool common=false;
 bool Pipelines(){if(drawPso&&computePso)return true;
 D3D12_ROOT_PARAMETER param{};param.ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;param.ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
 D3D12_ROOT_SIGNATURE_DESC desc{};desc.Flags=D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;desc.NumParameters=1;desc.pParameters=&param;Ptr<ID3DBlob> blob,error;
 if(FAILED(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error))||FAILED(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root))))return false;
 D3D12_GRAPHICS_PIPELINE_STATE_DESC g{};g.pRootSignature=root.Get();g.VS=shaders[0].empty()?D3D12_SHADER_BYTECODE{bridge_vs,sizeof bridge_vs}:D3D12_SHADER_BYTECODE{shaders[0].data(),shaders[0].size()};g.PS=shaders[1].empty()?D3D12_SHADER_BYTECODE{bridge_ps,sizeof bridge_ps}:D3D12_SHADER_BYTECODE{shaders[1].data(),shaders[1].size()};const char* names[]={"POSITION","COLOR","TEXCOORD","NORMAL","TANGENT"};std::vector<D3D12_INPUT_ELEMENT_DESC> layout;for(const auto& e:elements)layout.push_back({names[e.semantic],e.index,static_cast<DXGI_FORMAT>(e.format),0,e.offset,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0});g.InputLayout={layout.data(),static_cast<UINT>(layout.size())};g.SampleMask=UINT_MAX;g.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;g.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;g.RasterizerState.DepthClipEnable=TRUE;g.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;g.PrimitiveTopologyType=topology==1?D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT:topology<=3?D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE:D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;g.NumRenderTargets=1;g.RTVFormats[0]=DXGI_FORMAT_B8G8R8A8_UNORM;g.SampleDesc.Count=1;
 if(FAILED(device->CreateGraphicsPipelineState(&g,IID_PPV_ARGS(&drawPso))))return false;
 D3D12_COMPUTE_PIPELINE_STATE_DESC c{};c.pRootSignature=root.Get();c.CS=shaders[2].empty()?D3D12_SHADER_BYTECODE{bridge_cs,sizeof bridge_cs}:D3D12_SHADER_BYTECODE{shaders[2].data(),shaders[2].size()};if(FAILED(device->CreateComputePipelineState(&c,IID_PPV_ARGS(&computePso))))return false;
 D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC b{};b.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;b.Width=1280ULL*720*4;b.Height=b.DepthOrArraySize=b.MipLevels=1;b.SampleDesc.Count=1;b.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;b.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
 if(computeBuffer)return true;return SUCCEEDED(device->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&b,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&computeBuffer)));}
 bool Wait(std::uint64_t value){if(value>submitted)return false;if(fence->GetCompletedValue()>=value)return true;return SUCCEEDED(fence->SetEventOnCompletion(value,event))&&WaitForSingleObjectEx(event,5000,FALSE)==WAIT_OBJECT_0;}
 bool Init(){if(device)return true;Ptr<ID3D12Device> next;if(FAILED(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&next))))return false;
 D3D12_COMMAND_QUEUE_DESC q{};Ptr<ID3D12CommandQueue> qu;Ptr<ID3D12CommandAllocator> a;Ptr<ID3D12GraphicsCommandList> l;Ptr<ID3D12Fence> f;
 if(FAILED(next->CreateCommandQueue(&q,IID_PPV_ARGS(&qu)))||FAILED(next->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&a)))||FAILED(next->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,a.Get(),nullptr,IID_PPV_ARGS(&l)))||FAILED(l->Close())||FAILED(next->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&f))))return false;
 event=CreateEventEx(nullptr,nullptr,0,EVENT_MODIFY_STATE|SYNCHRONIZE);if(!event)return false;device=next;queue=qu;allocator=a;list=l;fence=f;return true;}
 public:
 std::int64_t Layout(const D12Layout& r,std::vector<D12Element> next){
 if(r.version!=1||r.reserved||r.count!=next.size()||next.size()>16||r.topology<1||r.topology>5)return -22;
 for(std::size_t i=0;i<next.size();++i){const auto& e=next[i];const auto size=FormatBytes(e.format);if(e.semantic>4||e.index>15||!size||e.offset>2048-size||e.offset%4)return -22;for(std::size_t j=0;j<i;++j)if(next[j].semantic==e.semantic&&next[j].index==e.index)return -22;}
 if(!Init())return -95;if(!Wait(submitted))return -110;
 auto previous=std::move(elements);const auto oldTopology=topology;auto oldDraw=drawPso,oldCompute=computePso;auto oldRoot=root;auto oldBuffer=computeBuffer;
 elements=std::move(next);topology=r.topology;drawPso.Reset();computePso.Reset();if(Pipelines())return 0;
 elements=std::move(previous);topology=oldTopology;drawPso=oldDraw;computePso=oldCompute;root=oldRoot;computeBuffer=oldBuffer;return -22;
 }
 std::int64_t Buffer(const D12BufferRequest& r,std::vector<unsigned char> bytes){
 if(r.version!=1||r.kind>3||!r.id||r.id>16)return -22;
 if(!Init())return -95;if(!Wait(submitted))return -110;
 if(!r.kind){if(r.data||r.size||r.stride)return -22;return inputs.erase(r.id)?0:-2;}
 if(bytes.empty()||bytes.size()!=r.size||r.size>16*1024*1024)return -22;
 if(r.kind==1?(r.stride<4||r.stride>2048||r.stride%4||r.size%r.stride):(r.stride||r.size%(r.kind==2?2:4)))return -22;
 std::size_t total=bytes.size();for(const auto& item:inputs)if(item.first!=r.id)total+=item.second.bytes.size();if(total>64*1024*1024)return -12;
 D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_UPLOAD;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=bytes.size();desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
 Ptr<ID3D12Resource> resource;if(FAILED(device->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&resource))))return -12;
 void* mapped=nullptr;D3D12_RANGE empty{0,0};if(FAILED(resource->Map(0,&empty,&mapped)))return -5;std::memcpy(mapped,bytes.data(),bytes.size());D3D12_RANGE written{0,bytes.size()};resource->Unmap(0,&written);
 inputs[r.id]={resource,std::move(bytes),r.kind,r.stride};return 0;
 }
 std::int64_t Execute(D12Work& w,UserDevices& output){if(!ValidWork(w))return -22;const auto old=work;work=w;D12Request r{1,w.kind==2?7u:6u,1,0,0,{0,0,0,0}};const auto error=Run(r,output);if(error){work=old;return error;}w.fence=r.fence;return 0;}
 std::int64_t Upload(unsigned stage,std::vector<unsigned char> bytes){
 if(stage>2||bytes.size()<32||bytes.size()>1024*1024||std::memcmp(bytes.data(),"DXBC",4))return -22;
 if(!Init())return -95;if(!Wait(submitted))return -110;
 auto old=std::move(shaders[stage]);auto oldDraw=drawPso,oldCompute=computePso;auto oldRoot=root;auto oldBuffer=computeBuffer;
 shaders[stage]=std::move(bytes);drawPso.Reset();computePso.Reset();
 if(Pipelines())return 0;
 shaders[stage]=std::move(old);drawPso=oldDraw;computePso=oldCompute;root=oldRoot;computeBuffer=oldBuffer;return -22;
 }
 ~D12Bridge(){if(fence)Wait(submitted);if(event)CloseHandle(event);}
 std::int64_t Run(D12Request& r,UserDevices& output){
 if(r.version!=1||r.reserved||r.op>8)return -22;if(!Init())return -95;
 if(r.op==0){r.id=1;return 0;}
 if(r.id!=1)return -2;
 if(r.op==1){if(target)return -16;D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;d.Width=1280;d.Height=720;d.DepthOrArraySize=d.MipLevels=1;d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;d.SampleDesc.Count=1;d.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
 Ptr<ID3D12Resource> t,b;Ptr<ID3D12DescriptorHeap> h;
 if(FAILED(device->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_SHARED,&d,D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&t))))return -12;
 hp.Type=D3D12_HEAP_TYPE_READBACK;d={};d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;d.Width=1280ULL*720*4;d.Height=d.DepthOrArraySize=d.MipLevels=1;d.SampleDesc.Count=1;d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
 D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.NumDescriptors=1;
 if(FAILED(device->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&b)))||FAILED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&h))))return -12;
 device->CreateRenderTargetView(t.Get(),nullptr,h->GetCPUDescriptorHandleForHeapStart());target=t;readback=b;heap=h;common=false;return 0;}
 if(!target)return -2;
 if(r.op==8){if(!submitted||r.fence!=submitted)return -22;if(!Wait(submitted))return -110;
 if(!common){if(FAILED(allocator->Reset())||FAILED(list->Reset(allocator.Get(),nullptr)))return -5;D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition.pResource=target.Get();b.Transition.Subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;b.Transition.StateBefore=D3D12_RESOURCE_STATE_RENDER_TARGET;b.Transition.StateAfter=D3D12_RESOURCE_STATE_COMMON;list->ResourceBarrier(1,&b);if(FAILED(list->Close()))return -5;ID3D12CommandList* l[]={list.Get()};queue->ExecuteCommandLists(1,l);if(FAILED(queue->Signal(fence.Get(),++submitted)))return -5;common=true;}
 HANDLE textureHandle=nullptr,fenceHandle=nullptr;if(FAILED(device->CreateSharedHandle(target.Get(),nullptr,GENERIC_ALL,nullptr,&textureHandle)))return -95;
 if(FAILED(device->CreateSharedHandle(fence.Get(),nullptr,GENERIC_ALL,nullptr,&fenceHandle))){CloseHandle(textureHandle);return -95;}
 const auto released=submitted+1;const bool ok=output.ImportTexture(textureHandle,fenceHandle,submitted,released,0x443132);CloseHandle(textureHandle);CloseHandle(fenceHandle);if(!ok)return -95;submitted=released;r.fence=submitted;return 0;}
 if(r.op==2||r.op==6||r.op==7){if(r.op==6&&(work.kind==2||!ValidWork(work)))return -22;if(r.op==7){auto check=work;check.kind=2;if(!ValidWork(check))return -22;}for(float c:r.color)if(!(c>=0&&c<=1))return -22;if(!Wait(submitted))return -110;
 if(r.op!=2&&!Pipelines())return -95;
 if(FAILED(allocator->Reset())||FAILED(list->Reset(allocator.Get(),nullptr)))return -5;
 if(common){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition.pResource=target.Get();b.Transition.Subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;b.Transition.StateBefore=D3D12_RESOURCE_STATE_COMMON;b.Transition.StateAfter=D3D12_RESOURCE_STATE_RENDER_TARGET;list->ResourceBarrier(1,&b);common=false;}
 if(r.op==6){list->SetGraphicsRootSignature(root.Get());list->SetPipelineState(drawPso.Get());const auto rtv=heap->GetCPUDescriptorHandleForHeapStart();list->OMSetRenderTargets(1,&rtv,FALSE,nullptr);D3D12_VIEWPORT vp{0,0,1280,720,0,1};D3D12_RECT rect{0,0,1280,720};list->RSSetViewports(1,&vp);list->RSSetScissorRects(1,&rect);list->IASetPrimitiveTopology(static_cast<D3D_PRIMITIVE_TOPOLOGY>(topology));if(work.vertex){const auto& b=inputs.at(work.vertex);D3D12_VERTEX_BUFFER_VIEW view{b.resource->GetGPUVirtualAddress(),static_cast<UINT>(b.bytes.size()),b.stride};list->IASetVertexBuffers(0,1,&view);}else list->IASetVertexBuffers(0,0,nullptr);
 if(work.kind==1){const auto& b=inputs.at(work.index);D3D12_INDEX_BUFFER_VIEW view{b.resource->GetGPUVirtualAddress(),static_cast<UINT>(b.bytes.size()),b.kind==2?DXGI_FORMAT_R16_UINT:DXGI_FORMAT_R32_UINT};list->IASetIndexBuffer(&view);list->DrawIndexedInstanced(work.count,work.instances,work.first,work.baseVertex,work.startInstance);}else{list->IASetIndexBuffer(nullptr);list->DrawInstanced(work.count,work.instances,work.first,work.startInstance);}}
 if(r.op==7){list->SetComputeRootSignature(root.Get());list->SetPipelineState(computePso.Get());list->SetComputeRootUnorderedAccessView(0,computeBuffer->GetGPUVirtualAddress());list->Dispatch(work.x,work.y,work.z);
 D3D12_RESOURCE_BARRIER barriers[2]{};for(auto& b:barriers){b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition.Subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;}barriers[0].Transition.pResource=computeBuffer.Get();barriers[0].Transition.StateBefore=D3D12_RESOURCE_STATE_UNORDERED_ACCESS;barriers[0].Transition.StateAfter=D3D12_RESOURCE_STATE_COPY_SOURCE;barriers[1].Transition.pResource=target.Get();barriers[1].Transition.StateBefore=D3D12_RESOURCE_STATE_RENDER_TARGET;barriers[1].Transition.StateAfter=D3D12_RESOURCE_STATE_COPY_DEST;list->ResourceBarrier(2,barriers);
 D3D12_TEXTURE_COPY_LOCATION from{},to{};from.pResource=computeBuffer.Get();from.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;from.PlacedFootprint.Footprint={DXGI_FORMAT_B8G8R8A8_UNORM,1280,720,1,5120};to.pResource=target.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&to,0,0,0,&from,nullptr);for(auto& b:barriers)std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(2,barriers);}
 if(r.op==2)list->ClearRenderTargetView(heap->GetCPUDescriptorHandleForHeapStart(),r.color,0,nullptr);
 D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;barrier.Transition.pResource=target.Get();barrier.Transition.Subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;barrier.Transition.StateBefore=D3D12_RESOURCE_STATE_RENDER_TARGET;barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_COPY_SOURCE;list->ResourceBarrier(1,&barrier);
 D3D12_TEXTURE_COPY_LOCATION src{},dst{};src.pResource=target.Get();src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;dst.pResource=readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint.Footprint={DXGI_FORMAT_B8G8R8A8_UNORM,1280,720,1,5120};list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
 std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);list->ResourceBarrier(1,&barrier);if(FAILED(list->Close()))return -5;ID3D12CommandList* lists[]={list.Get()};queue->ExecuteCommandLists(1,lists);if(FAILED(queue->Signal(fence.Get(),++submitted)))return -5;r.fence=submitted;return 0;}
 if(r.op==3)return r.fence>submitted?-22:Wait(r.fence)?0:-110;
 if(r.op==4){if(!submitted||r.fence!=submitted)return -22;if(!Wait(r.fence))return -110;void* data=nullptr;D3D12_RANGE range{0,1280*720*4};if(FAILED(readback->Map(0,&range,&data)))return -5;
 bool ok=false;try{ok=output.WritePixels(0,0,1280,720,data,1280*720*4,5120);}catch(...){D3D12_RANGE empty{0,0};readback->Unmap(0,&empty);throw;}D3D12_RANGE empty{0,0};readback->Unmap(0,&empty);return ok?0:-5;}
 if(!Wait(submitted))return -110;target.Reset();readback.Reset();heap.Reset();return 0;
 }
};
}}
