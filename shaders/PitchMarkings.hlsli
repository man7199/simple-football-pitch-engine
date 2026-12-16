// The painted lines of a football pitch as a distance function, used by the ground (to draw them) and
// by grass generation (to paint the blades that stand on them white).
//
// The pitch is centred on the origin with its length along X. Measurements are the standard ones in cm.

#ifndef PITCH_MARKINGS_HLSLI
#define PITCH_MARKINGS_HLSLI

/** Distance from p to the segment a-b. */
float SegmentDistance(float2 p, float2 a, float2 b)
{
	const float2 ab = b - a;
	const float t = saturate(dot(p - a, ab) / max(dot(ab, ab), 0.0001f));
	return length(p - (a + ab * t));
}

/** Distance from p to the outline of an axis-aligned rectangle. */
float RectangleOutlineDistance(float2 p, float2 center, float2 halfSize)
{
	const float2 d = abs(p - center) - halfSize;
	const float outside = length(max(d, 0.0f));
	const float inside = min(max(d.x, d.y), 0.0f);
	return abs(outside + inside);
}

/** Distance from p to the middle of the nearest painted line, in cm. */
float PitchLineDistance(float2 p, float2 halfSize)
{
	// Touchlines and goal lines, halfway line, centre circle and centre spot.
	float lineDistance = RectangleOutlineDistance(p, float2(0.0f, 0.0f), halfSize);
	lineDistance = min(lineDistance, SegmentDistance(p, float2(0.0f, -halfSize.y), float2(0.0f, halfSize.y)));
	lineDistance = min(lineDistance, abs(length(p) - 915.0f));
	lineDistance = min(lineDistance, max(length(p) - 15.0f, 0.0f));

	// Both ends: penalty area, goal area, penalty spot and the arc outside the penalty area.
	[unroll]
	for (int side = -1; side <= 1; side += 2)
	{
		const float goalLineX = (float)side * halfSize.x;
		lineDistance = min(lineDistance, RectangleOutlineDistance(p, float2(goalLineX - (float)side * 825.0f, 0.0f), float2(825.0f, 2016.0f)));
		lineDistance = min(lineDistance, RectangleOutlineDistance(p, float2(goalLineX - (float)side * 275.0f, 0.0f), float2(275.0f, 916.0f)));

		const float2 penaltySpot = float2(goalLineX - (float)side * 1100.0f, 0.0f);
		lineDistance = min(lineDistance, max(length(p - penaltySpot) - 12.0f, 0.0f));

		const bool outsideArea = (float)side * p.x < halfSize.x - 1650.0f;
		if (outsideArea)
		{
			lineDistance = min(lineDistance, abs(length(p - penaltySpot) - 915.0f));
		}
	}
	return lineDistance;
}

#endif // PITCH_MARKINGS_HLSLI
