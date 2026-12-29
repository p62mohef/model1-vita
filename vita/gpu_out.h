// What the picture asks of a graphics chip (gpu_picture.inl uses it; vita/gxm.h is the console's, tests/gpu_soft.h
// one made of code, to compare). Everything on the picture's thread, one picture at a time.
#pragma once
#include <cstddef>
#include <cstdint>
struct model1_gpu_out
{
	static constexpr int W = 960, H = 544, LAYER_H = 384, QUADS = 48000;
	struct corner { float x, y, z; uint32_t colour; };         // colour: bytes red, green, blue, 255
	enum { CHECKER, FREE, FREE_CHECKER, ALPHAS };              // images of one byte a pixel, W x H
	virtual ~model1_gpu_out() = default;
	corner *corners = nullptr;                                 // room for QUADS x 4, written between wait() and end()
	uint8_t *alphas[ALPHAS]{};                                 // CHECKER: 255 where (x ^ y) is even; the others the picture's
	uint32_t *layers[10]{};                                    // W x LAYER_H each: colour, and on top how much of what's below shows
	virtual void wait() = 0;                                   // for the last picture: until then none of that can change
	virtual void begin(const float *rows) = 0;                 // rows: where each output row falls in a layer (its H rows)
	virtual void quads(int first, int count, bool by_alpha) = 0;       // corners in order round each; by_alpha: only as much as the alpha says
	virtual void alpha(int which, int x1, int y1, int x2, int y2) = 0; // the alpha there (both ends in): that image's
	virtual void layer(int which, const uint64_t *there) = 0;  // over the picture; there: each output row's stretches of 16 with something
	virtual void end() = 0;
};
