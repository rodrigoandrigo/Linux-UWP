float4 vs(uint id:SV_VertexID):SV_Position {float2 p=float2((id<<1)&2,id&2);return float4(p*float2(2,-2)+float2(-1,1),0,1);}
float4 ps():SV_Target {return float4(0,1,0,1);}
RWByteAddressBuffer pixels:register(u0);
[numthreads(8,8,1)] void cs(uint3 id:SV_DispatchThreadID){if(id.x<1280&&id.y<720)pixels.Store((id.y*1280+id.x)*4,0xffff00ff);}
float4 ps_alt():SV_Target {return float4(1,1,0,1);}
float4 vs_buffer(float4 position:POSITION):SV_Position {return position;}
struct Colored {float4 position:SV_Position;float4 color:COLOR0;};
Colored vs_color(float2 position:POSITION0,float4 color:COLOR0){Colored o;o.position=float4(position,0,1);o.color=color;return o;}
float4 ps_color(Colored input):SV_Target{return input.color;}
[numthreads(8,8,1)] void cs_alt(uint3 id:SV_DispatchThreadID){if(id.x<1280&&id.y<720)pixels.Store((id.y*1280+id.x)*4,0xff00ffff);}
