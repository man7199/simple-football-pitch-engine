// The mowing stripes: bands across the length of the pitch, alternately darker and lighter. Used by
// the ground and by grass generation, so both fade out the same way.
//
// Why they need filtering: from eye height a 5.5 m band seen 90 m away is less than a pixel tall. One
// sample per pixel then lands on a light or a dark band almost at random, and the result is moire: a
// false pattern of wide, wavy bands. It moves far faster than the camera does, so walking, turning or
// jumping makes it slide across the far field like flowing water.
//
// The fix is the one a texture's mipmaps give for free: average the stripes over what one pixel
// covers on the ground (its footprint). Close up that is a fraction of a centimetre and the stripes
// stay sharp; once a pixel covers a light and a dark band, they fade to the middle colour.

#ifndef MOWING_STRIPES_HLSLI
#define MOWING_STRIPES_HLSLI

/**
 * Integral of the stripe wave from 0 to u. The wave is -1 on [0, width), +1 on [width, 2 width), and so on,
 * so the integral is a triangle wave: 0 at every second edge, -width half-way between.
 */
float StripeIntegral(float u, float width)
{
	return -width * (1.0f - abs(1.0f - 2.0f * frac(u / (2.0f * width))));
}

/**
 * The stripe at u (cm across the bands, from the first edge): -1 dark .. +1 light, averaged over a pixel
 * footprint of footprint cm. A box filter (exact average, from the integral), then a fade to 0 while a
 * pixel grows from half a band to a whole band: a box filter alone still leaves a faint moire there.
 */
float GetFilteredStripe(float u, float width, float footprint)
{
	width = max(width, 1.0f);
	// At least 1 cm: u is large on the endless field, and float precision would make a smaller box noisy.
	const float box = max(footprint, 1.0f);
	const float average = (StripeIntegral(u + 0.5f * box, width) - StripeIntegral(u - 0.5f * box, width)) / box;
	return average * (1.0f - smoothstep(0.5f, 1.0f, footprint / width));
}

/**
 * How much ground along X one pixel covers at a point on the ground, for compute shaders (no ddx/ddy).
 * Seen at a grazing angle a pixel is stretched along the view direction: it covers d / PixelsPerCm across,
 * and d * d / (PixelsPerCm * h) along the view (h = the camera's height above the point). The X footprint
 * mixes the two by the view's direction, as fwidth would.
 */
float GetGroundFootprintX(float3 cameraPosition, float3 groundPoint, float pixelsPerCm)
{
	const float3 toPoint = groundPoint - cameraPosition;
	const float d = max(length(toPoint), 1.0f);
	const float h = max(-toPoint.z, 1.0f);
	const float2 flat = toPoint.xy;
	const float flatLength = length(flat);
	const float2 along = (flatLength > 0.001f) ? abs(flat / flatLength) : float2(0.0f, 0.0f);
	const float across = d / pixelsPerCm;
	const float stretched = d * d / (pixelsPerCm * h);
	return along.x * stretched + along.y * across;
}

#endif // MOWING_STRIPES_HLSLI
