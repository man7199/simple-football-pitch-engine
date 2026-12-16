// EXAMPLE: a spinning triangle with no vertex buffer. Delete with TrianglePass.

cbuffer TriangleConstants : register(b0)
{
	float Time;
	float AspectRatio;
	float2 Padding;
};

struct VertexOutput
{
	float4 Position : SV_Position;
	float3 Color : COLOR0;
};

VertexOutput MainVS(uint vertexId : SV_VertexID)
{
	// Three corners of a triangle around the centre, 120 degrees apart, turning with time.
	const float angle = Time + (float)vertexId * 2.0943951f;	// 2 * pi / 3
	float2 corner = float2(sin(angle), cos(angle)) * 0.5f;
	corner.x /= AspectRatio;

	VertexOutput output;
	output.Position = float4(corner, 0.5f, 1.0f);
	output.Color = float3(vertexId == 0 ? 1.0f : 0.0f, vertexId == 1 ? 1.0f : 0.0f, vertexId == 2 ? 1.0f : 0.0f);	// red, green, blue corners
	return output;
}

float4 MainPS(VertexOutput input) : SV_Target0
{
	return float4(input.Color, 1.0f);
}
