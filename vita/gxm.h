// The console's graphics chip for the picture (gpu_out.h), through sceGxm. The shaders are vita2d's (gxp.h): a colour,
// and an image. (Included by main.cpp, which has the screens g_fb, g_back and text's font.)
#pragma once
#include "../src/machine/gpu_out.h"
#include "gxp.h"
#include <psp2/gxm.h>

struct gxm_out final : model1_gpu_out
{
	std::string bad;                                      // why it can't be used, if it can't
	std::string off;                                      // it can, but its test picture looks wrong: only if asked for
	int far = 0, near = 0, most = 0;                      // the test picture's points: wrong to the eye, a little off; the most off
	std::function<const char *()> status;                 // the line of text over the picture
	std::atomic<uint64_t> took_us{0};                     // from asking for a picture to its being done
	std::atomic<int> done{0};
	bool layers_in_cdram = false;

	static constexpr int BLOCKS = 5, BLOCK = W / BLOCKS, TEXT_H = 12, EXTRA = 64;
	using image_corner = texel;

	SceGxmContext *ctx = nullptr;
	SceGxmRenderTarget *target = nullptr;
	SceGxmColorSurface surface[3];
	SceGxmDepthStencilSurface depth;
	SceGxmSyncObject *sync[3]{};
	SceGxmShaderPatcher *patcher = nullptr;
	SceGxmVertexProgram *v_colour = nullptr, *v_image = nullptr;
	SceGxmFragmentProgram *f_colour = nullptr, *f_by_alpha = nullptr, *f_layer = nullptr, *f_alpha = nullptr;
	const SceGxmProgramParameter *wvp_colour = nullptr, *wvp_image = nullptr;
	SceGxmTexture layer_tex[10], map_tex[5], alpha_tex[ALPHAS], text_tex;
	uint16_t *index = nullptr;
	image_corner *mesh = nullptr, *extra = nullptr;
	uint32_t *text_px = nullptr;
	std::string text_was;
	int extras = 0, vertex_now = 0;
	const void *fragment_now = nullptr;
	bool mesh_made = false, own_screen = false;
	uint64_t asked = 0;

	struct shown { void *base; gxm_out *me; uint64_t asked; };
	static void show(const void *data)                    // on the chip's own thread, with the picture done
	{
		const shown &s = *static_cast<const shown *>(data);
		s.me->took_us += now_us() - s.asked; s.me->done++;
		SceDisplayFrameBuf f = {};
		f.size = sizeof f; f.base = s.base; f.pitch = W; f.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8; f.width = W; f.height = H;
		sceDisplaySetFrameBuf(&f, SCE_DISPLAY_SETBUF_NEXTFRAME);
		sceDisplayWaitVblankStart();                      // (until then the one before is on the screen)
	}

	bool ok(int r, const char *what)
	{
		if (r < 0 && bad.empty()) { char s[80]; snprintf(s, sizeof s, "%s: %08x", what, unsigned(r)); bad = s; }
		return bad.empty();
	}
	void *memory(SceKernelMemBlockType type, size_t size, unsigned usse = 0, unsigned *offset = nullptr)      // usse: 1 vertex, 2 fragment
	{
		if (!bad.empty()) return nullptr;
		const size_t unit = type == SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW ? 256 << 10 : 4 << 10;
		size = (size + unit - 1) & ~(unit - 1);
		const SceUID id = sceKernelAllocMemBlock("gpu", type, size, nullptr);
		void *p = nullptr;
		if (!ok(id, "sceKernelAllocMemBlock") || !ok(sceKernelGetMemBlockBase(id, &p), "sceKernelGetMemBlockBase")) return nullptr;
		if (usse == 1) ok(sceGxmMapVertexUsseMemory(p, size, offset), "sceGxmMapVertexUsseMemory");
		else if (usse == 2) ok(sceGxmMapFragmentUsseMemory(p, size, offset), "sceGxmMapFragmentUsseMemory");
		else ok(sceGxmMapMemory(p, size, SceGxmMemoryAttribFlags(SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE)), "sceGxmMapMemory");
		return bad.empty() ? p : nullptr;
	}
	static void *host_alloc(void *, SceSize n) { return malloc(n); }
	static void host_free(void *, void *p) { free(p); }

	bool start()
	{
		constexpr auto PLAIN = SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, VIDEO = SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW;
		SceGxmInitializeParams init = {};
		init.displayQueueMaxPendingCount = 2;
		init.displayQueueCallback = show;
		init.displayQueueCallbackDataSize = sizeof(shown);
		init.parameterBufferSize = SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE;
		if (!ok(sceGxmInitialize(&init), "sceGxmInitialize")) return false;
		SceGxmContextParams c = {};
		c.hostMem = malloc(c.hostMemSize = SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE);
		c.vdmRingBufferMem = memory(PLAIN, c.vdmRingBufferMemSize = SCE_GXM_DEFAULT_VDM_RING_BUFFER_SIZE);
		c.vertexRingBufferMem = memory(PLAIN, c.vertexRingBufferMemSize = SCE_GXM_DEFAULT_VERTEX_RING_BUFFER_SIZE);
		c.fragmentRingBufferMem = memory(PLAIN, c.fragmentRingBufferMemSize = SCE_GXM_DEFAULT_FRAGMENT_RING_BUFFER_SIZE);
		c.fragmentUsseRingBufferMem = memory(PLAIN, c.fragmentUsseRingBufferMemSize = SCE_GXM_DEFAULT_FRAGMENT_USSE_RING_BUFFER_SIZE, 2, &c.fragmentUsseRingBufferOffset);
		if (!bad.empty() || !ok(sceGxmCreateContext(&c, &ctx), "sceGxmCreateContext")) return false;
		SceGxmRenderTargetParams t = {};
		t.width = W; t.height = H; t.scenesPerFrame = 1; t.multisampleMode = SCE_GXM_MULTISAMPLE_NONE; t.driverMemBlock = -1;
		if (!ok(sceGxmCreateRenderTarget(&t, &target), "sceGxmCreateRenderTarget")) return false;
		for (int i = 0; i < 3; i++) {
			ok(sceGxmMapMemory(g_fb[i], (W * H * 4 + 0x3ffff) & ~size_t(0x3ffff), SceGxmMemoryAttribFlags(SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE)), "sceGxmMapMemory (screen)");
			ok(sceGxmColorSurfaceInit(&surface[i], SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
				SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, W, H, W, g_fb[i]), "sceGxmColorSurfaceInit");
			ok(sceGxmSyncObjectCreate(&sync[i]), "sceGxmSyncObjectCreate");
		}
		void *const z = memory(PLAIN, W * H * 4);
		if (!bad.empty() || !ok(sceGxmDepthStencilSurfaceInit(&depth, SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24, SCE_GXM_DEPTH_STENCIL_SURFACE_TILED,
			W, z, nullptr), "sceGxmDepthStencilSurfaceInit")) return false;

		SceGxmShaderPatcherParams p = {};
		p.hostAllocCallback = host_alloc; p.hostFreeCallback = host_free;
		p.bufferMem = memory(PLAIN, p.bufferMemSize = 64 << 10);
		p.vertexUsseMem = memory(PLAIN, p.vertexUsseMemSize = 64 << 10, 1, &p.vertexUsseOffset);
		p.fragmentUsseMem = memory(PLAIN, p.fragmentUsseMemSize = 64 << 10, 2, &p.fragmentUsseOffset);
		if (!bad.empty() || !ok(sceGxmShaderPatcherCreate(&p, &patcher), "sceGxmShaderPatcherCreate")) return false;
		return programs() && images();
	}
	bool programs()
	{
		static const unsigned char *const CODE[4] = { gxp_color_v, gxp_color_f, gxp_texture_v, gxp_texture_f };
		SceGxmShaderPatcherId id[4];
		const SceGxmProgram *code[4];
		for (int i = 0; i < 4; i++) {
			code[i] = reinterpret_cast<const SceGxmProgram *>(CODE[i]);
			if (!ok(sceGxmProgramCheck(code[i]), "sceGxmProgramCheck") || !ok(sceGxmShaderPatcherRegisterProgram(patcher, code[i], &id[i]), "sceGxmShaderPatcherRegisterProgram")) return false;
		}
		const auto vertex = [&](int k, const char *second, SceGxmAttributeFormat format, int parts, unsigned stride, SceGxmVertexProgram **to) {
			const SceGxmProgramParameter *const a = sceGxmProgramFindParameterByName(code[k], "aPosition"), *const b = sceGxmProgramFindParameterByName(code[k], second);
			if (!a || !b) { bad = std::string("no ") + second; return; }
			SceGxmVertexAttribute at[2] = {};
			at[0].offset = 0; at[0].format = SCE_GXM_ATTRIBUTE_FORMAT_F32; at[0].componentCount = 3; at[0].regIndex = sceGxmProgramParameterGetResourceIndex(a);
			at[1].offset = 12; at[1].format = format; at[1].componentCount = parts; at[1].regIndex = sceGxmProgramParameterGetResourceIndex(b);
			SceGxmVertexStream s = {};
			s.stride = stride; s.indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
			ok(sceGxmShaderPatcherCreateVertexProgram(patcher, id[k], at, 2, &s, 1, to), "sceGxmShaderPatcherCreateVertexProgram");
		};
		vertex(0, "aColor", SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, sizeof(corner), &v_colour);
		vertex(2, "aTexcoord", SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, sizeof(image_corner), &v_image);
		const int RGB = SCE_GXM_COLOR_MASK_R | SCE_GXM_COLOR_MASK_G | SCE_GXM_COLOR_MASK_B;
		const auto fragment = [&](int k, int mask, SceGxmBlendFactor src, SceGxmBlendFactor dst, SceGxmFragmentProgram **to) {
			SceGxmBlendInfo b = {};
			b.colorMask = mask;
			b.colorFunc = b.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
			b.colorSrc = src; b.colorDst = dst;
			b.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE; b.alphaDst = SCE_GXM_BLEND_FACTOR_ZERO;
			if (bad.empty()) ok(sceGxmShaderPatcherCreateFragmentProgram(patcher, id[k], SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, &b, code[k - 1], to), "sceGxmShaderPatcherCreateFragmentProgram");
		};
		fragment(1, RGB, SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_ZERO, &f_colour);
		fragment(1, RGB, SCE_GXM_BLEND_FACTOR_DST_ALPHA, SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA, &f_by_alpha);
		fragment(3, RGB, SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_SRC_ALPHA, &f_layer);
		fragment(3, SCE_GXM_COLOR_MASK_A, SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_ZERO, &f_alpha);
		wvp_colour = sceGxmProgramFindParameterByName(code[0], "wvp");
		wvp_image = sceGxmProgramFindParameterByName(code[2], "wvp");
		if (!wvp_colour || !wvp_image) bad = "no wvp";
		return bad.empty();
	}
	bool images()
	{
		constexpr auto PLAIN = SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, VIDEO = SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW;
		constexpr size_t LAYER = size_t(W) * LAYER_H * 4;
		corners = static_cast<corner *>(memory(PLAIN, size_t(QUADS) * 4 * sizeof(corner)));
		if (!corners) return false;
		// The layers' images where this core writes sooner
		const auto fill = [](uint32_t *p) {
			const uint64_t t0 = now_us();
			const uint32x4_t v = vdupq_n_u32(0xff000000);
			for (int r = 0; r < 4; r++) for (size_t i = 0; i < size_t(W) * H; i += 4) vst1q_u32(p + i, v);
			return (now_us() - t0) / 4000.0;
		};
		plain_ms = fill(reinterpret_cast<uint32_t *>(corners)); video_ms = fill(g_fb[g_back]);
		layers_in_cdram = video_ms <= plain_ms;
		for (int i = 0; i < 10; i++) {
			layers[i] = static_cast<uint32_t *>(memory(layers_in_cdram ? VIDEO : PLAIN, LAYER));
			if (!layers[i]) return false;
			std::fill_n(layers[i], LAYER / 4, 0xff000000);
			image(layer_tex[i], layers[i], SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ARGB, W, LAYER_H, true);
		}
		for (int i = 0; i < ALPHAS; i++) {
			alphas[i] = static_cast<uint8_t *>(memory(i == CHECKER ? VIDEO : PLAIN, W * H));
			if (!alphas[i]) return false;
			for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) alphas[i][y * W + x] = i == CHECKER && (x ^ y) & 1 ? 0 : 255;
			image(alpha_tex[i], alphas[i], SCE_GXM_TEXTURE_FORMAT_U8_RRRR, W, H, false);
		}
		for (int i = 0; i < 5; i++) {                     // (seldom written)
			const int w = i < 4 ? MAP_W : SKY_W, h = i < 4 ? MAP_H : SKY_H;
			maps[i] = static_cast<uint32_t *>(memory(VIDEO, size_t(w) * h * 4));
			if (!maps[i]) return false;
			std::fill_n(maps[i], size_t(w) * h, 0xff000000);
			image(map_tex[i], maps[i], SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ARGB, w, h, true);
		}
		texels = static_cast<texel *>(memory(PLAIN, size_t(STRIPS) * 4 * sizeof(texel)));
		text_px = static_cast<uint32_t *>(memory(PLAIN, W * 16 * 4));
		index = static_cast<uint16_t *>(memory(PLAIN, 16384 * 6 * 2));
		mesh = static_cast<image_corner *>(memory(PLAIN, size_t(BLOCKS) * H * 4 * sizeof(image_corner)));
		extra = static_cast<image_corner *>(memory(PLAIN, EXTRA * 4 * sizeof(image_corner)));
		if (!texels || !text_px || !index || !mesh || !extra) return false;
		memset(text_px, 0, W * 16 * 4);
		image(text_tex, text_px, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, W, 16, false);
		for (int i = 0; i < 16384; i++) { static const int K[6] = { 0, 1, 2, 0, 2, 3 }; for (int k = 0; k < 6; k++) index[i * 6 + k] = uint16_t(i * 4 + K[k]); }
		return bad.empty();
	}
	double plain_ms = 0, video_ms = 0;
	void image(SceGxmTexture &t, const void *px, SceGxmTextureFormat format, int w, int h, bool mix)
	{
		ok(sceGxmTextureInitLinear(&t, px, format, w, h, 0), "sceGxmTextureInitLinear");
		const auto f = mix ? SCE_GXM_TEXTURE_FILTER_LINEAR : SCE_GXM_TEXTURE_FILTER_POINT;
		sceGxmTextureSetMinFilter(&t, f); sceGxmTextureSetMagFilter(&t, f);
		sceGxmTextureSetUAddrMode(&t, SCE_GXM_TEXTURE_ADDR_CLAMP); sceGxmTextureSetVAddrMode(&t, SCE_GXM_TEXTURE_ADDR_CLAMP);
	}

	void wait() override { sceGxmFinish(ctx); }
	// Nothing of it left to be shown either: the screens are the processor's again
	void idle() { if (!own_screen) return; sceGxmFinish(ctx); sceGxmDisplayQueueFinish(); own_screen = false; }

	void use(bool images, const SceGxmFragmentProgram *f)
	{
		if (vertex_now != 1 + images) {
			vertex_now = 1 + images;
			sceGxmSetVertexProgram(ctx, images ? v_image : v_colour);
			static const float M[16] = { 2.0f / W, 0, 0, 0, 0, -2.0f / H, 0, 0, 0, 0, -2, 0, -1, 1, 1, 1 };
			void *u = nullptr;
			ok(sceGxmReserveVertexDefaultUniformBuffer(ctx, &u), "sceGxmReserveVertexDefaultUniformBuffer");
			if (u) sceGxmSetUniformDataF(u, images ? wvp_image : wvp_colour, 0, 16, M);
		}
		if (fragment_now != f) { fragment_now = f; sceGxmSetFragmentProgram(ctx, f); }
	}
	void begin(const float *rows) override
	{
		if (!mesh_made) {
			mesh_made = true;
			for (int b = 0; b < BLOCKS; b++) for (int y = 0; y < H; y++) {
				// (It mixes neighbours in 64ths, rounding down: a bit less than a pixel's centre is already 1/64 of the one
				// before, as the console's first test picture showed. Half a step more, and a centre is that pixel alone.)
				constexpr float HALF = 0.5f / 64;
				const float x1 = float(b * BLOCK), x2 = x1 + BLOCK, u1 = (x1 + HALF) / W, u2 = (x2 + HALF) / W, v = (rows[y] + HALF) / LAYER_H;
				image_corner *const k = mesh + (b * H + y) * 4;
				k[0] = { x1, float(y), 0.5f, u1, v }; k[1] = { x2, float(y), 0.5f, u2, v };
				k[2] = { x2, float(y + 1), 0.5f, u2, v }; k[3] = { x1, float(y + 1), 0.5f, u1, v };
			}
		}
		FB_W = W; FB_H = H; FB_PITCH = W;
		own_screen = true;
		asked = now_us();
		extras = 0; vertex_now = 0; fragment_now = nullptr;
		ok(sceGxmBeginScene(ctx, 0, target, nullptr, nullptr, sync[g_back], &surface[g_back], &depth), "sceGxmBeginScene");
		sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
		sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
	}
	void quads(int first, int count, bool by_alpha) override
	{
		use(false, by_alpha ? f_by_alpha : f_colour);
		for (; count > 0; first += 16384, count -= 16384) {
			sceGxmSetVertexStream(ctx, 0, corners + size_t(first) * 4);
			ok(sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, index, std::min(count, 16384) * 6), "sceGxmDraw");
		}
	}
	void put(const SceGxmFragmentProgram *f, const SceGxmTexture &t, float x1, float y1, float x2, float y2, float u1, float v1, float u2, float v2)
	{
		if (extras >= EXTRA) return;
		image_corner *const k = extra + extras++ * 4;
		k[0] = { x1, y1, 0.5f, u1, v1 }; k[1] = { x2, y1, 0.5f, u2, v1 }; k[2] = { x2, y2, 0.5f, u2, v2 }; k[3] = { x1, y2, 0.5f, u1, v2 };
		use(true, f);
		sceGxmSetFragmentTexture(ctx, 0, &t);
		sceGxmSetVertexStream(ctx, 0, k);
		ok(sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, index, 6), "sceGxmDraw");
	}
	void alpha(int which, int x1, int y1, int x2, int y2) override
	{
		const float a = float(x1), b = float(y1), c = float(x2 + 1), d = float(y2 + 1);
		put(f_alpha, alpha_tex[which], a, b, c, d, a / W, b / H, c / W, d / H);
	}
	void layer(int which, const uint64_t *there) override
	{
		bool any = false;
		for (int b = 0; b < BLOCKS; b++) {
			const uint64_t mine = ((1ull << BLOCK / 16) - 1) << b * (BLOCK / 16);
			for (int y = 0; y < H;) {
				if (!(there[y] & mine)) { y++; continue; }
				int end = y + 1;                          // (a few empty rows cost less than another call)
				for (int k = end; k < H && k < end + 8; k++) if (there[k] & mine) end = k + 1;
				if (!any) { any = true; use(true, f_layer); sceGxmSetFragmentTexture(ctx, 0, &layer_tex[which]); }
				sceGxmSetVertexStream(ctx, 0, mesh + b * H * 4);
				ok(sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, index + y * 6, (end - y) * 6), "sceGxmDraw");
				y = end;
			}
		}
	}
	void strips(int which, int first, int count) override
	{
		use(true, f_layer);
		sceGxmSetFragmentTexture(ctx, 0, &map_tex[which]);
		sceGxmSetVertexStream(ctx, 0, texels + size_t(first) * 4);
		ok(sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, index, count * 6), "sceGxmDraw");
	}
	void end() override
	{
		const std::string line = status ? status() : "";
		if (line != text_was) {
			text_was = line;
			for (int y = 0; y < TEXT_H; y++) for (int i = 0, x = 0; i < int(line.size()) && x + 8 <= W; i++, x += 7) {
				const int c = uint8_t(line[i]) < 32 || uint8_t(line[i]) > 126 ? '?' : line[i];
				for (int b = 0; b < 8; b++) text_px[y * W + x + b] = (FONT[c - 32][y] & (0x80 >> b)) ? 0x40e0ff : 0;
			}
		}
		if (!line.empty()) {
			const float w = std::min<float>(W - 4, line.size() * 7 + 1);
			put(f_layer, text_tex, 4, H - TEXT_H, 4 + w, H, 0, 0, w / W, TEXT_H / 16.0f);
		}
		__sync_synchronize();
		ok(sceGxmEndScene(ctx, nullptr, nullptr), "sceGxmEndScene");
		sceGxmPadHeartbeat(&surface[g_back], sync[g_back]);
		const shown s = { g_fb[g_back], this, asked };
		sceGxmDisplayQueueAddEntry(sync[(g_back + 2) % 3], sync[g_back], &s);
		g_back = (g_back + 1) % 3;
	}

	// Two layers, polygons and the checkerboard drawn by it, and looked at
	bool test(double *ms)
	{
		std::vector<float> rows(H);
		for (int y = 0; y < H; y++) rows[y] = float(y * 384 / 544) + 0.5f;
		const auto noise = [](uint32_t x, uint32_t y) { return ((x * 73856093u) ^ (y * 19349663u)) * 2654435761u >> 8; };
		for (int y = 0; y < LAYER_H; y++) for (int x = 0; x < W; x++) { layers[0][y * W + x] = noise(x, y); layers[1][y * W + x] = x < 400 ? 0xff000000 : 0x80000000 | (x & 63); }
		const auto box = [&](int i, float x1, float y1, float x2, float y2, uint32_t c) {
			corner *const k = corners + i * 4;
			k[0] = { x1, y1, 0.5f, c }; k[1] = { x2, y1, 0.5f, c }; k[2] = { x2, y2, 0.5f, c }; k[3] = { x1, y2, 0.5f, c };
		};
		box(0, 100, 100, 200, 200, 0xff302010); box(1, 200, 100, 300, 200, 0xff605040);
		std::vector<uint64_t> there(H, ~0ull);
		const int back = g_back;
		wait();
		begin(rows.data());
		layer(0, there.data());
		quads(0, 1, false);
		alpha(CHECKER, 0, 0, W - 1, H - 1);
		quads(1, 1, true);
		layer(1, there.data());
		const auto s = std::move(status);
		status = nullptr;
		end();
		status = s;
		wait();
		*ms = (now_us() - asked) / 1000.0;
		idle();
		mesh_made = false;
		const uint32_t *const px = g_fb[back];
		std::string where;
		for (int y = 0; y < H; y += 3) for (int x = 0; x < W; x += 5) {
			uint32_t want = noise(x, y * 384 / 544) & 0xffffff;
			if (y >= 100 && y < 200) { if (x >= 100 && x < 200) want = 0x102030; else if (x >= 200 && x < 300 && !((x ^ y) & 1)) want = 0x405060; }
			const uint32_t got = px[y * W + x];
			int apart = 0;
			for (int c = 0; c < 3; c++) {
				int v = int(want >> (16 - c * 8) & 255);
				if (x >= 400) v = std::min(255, v * 128 / 255 + (c == 2 ? x & 63 : 0));
				apart = std::max(apart, std::abs(v - int(got >> c * 8 & 255)));
			}
			most = std::max(most, apart);
			near += apart > 4;
			if (apart > 24 && far++ < 6) { char t[64]; snprintf(t, sizeof t, " (%d,%d) %06x %08x", x, y, unsigned(want), unsigned(got)); where += t; }
		}
		std::fill_n(layers[0], size_t(W) * LAYER_H, 0xff000000); std::fill_n(layers[1], size_t(W) * LAYER_H, 0xff000000);
		if (far > 60 && bad.empty()) {
			off = "the test picture has " + std::to_string(far) + " points wrong:" + where;
			if (FILE *const f = fopen("ux0:data/model1/gpu_test.raw", "wb")) {
				std::vector<uint32_t> line(W);
				for (int y = 0; y < H; y++) { std::copy_n(px + y * W, W, line.data()); fwrite(line.data(), 4, W, f); }
				fclose(f);
			}
		}
		return bad.empty();
	}
};
