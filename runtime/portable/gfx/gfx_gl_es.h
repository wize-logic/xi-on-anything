/*
 * What OpenGL ES 3.1 lacks of the desktop GL that gfx_gl.c uses. Only
 * gfx_gl.c includes this, and only its ES build (GFX_GLES) calls it.
 *
 *  - Texels: ES takes RGBA, D3D has BGRA. The 16-bit formats are rotated on
 *    upload. Reads come back as RGBA8 and are packed into D3D's format.
 *  - DXT: Mali GPUs may have no S3TC, so its blocks are unpacked to RGBA8.
 *  - Vertices: Mali's texture buffers are too small for gfx_gl.c's streams,
 *    so the vertex functions read attributes instead (es_streams).
 */
#pragma once

#include <stdint.h>
#include <string.h>

/* A1R5G5B5 and X1R5G5B5 have alpha on top; GL's 5551 has it at the bottom. */
static void es_rotate16(uint16_t *d, const uint8_t *s, uint32_t n, int by)
{
	for (uint32_t i = 0; i < n; ++i) {
		uint16_t v;

		memcpy(&v, s + 2 * (size_t)i, 2);
		d[i] = (uint16_t)(v << by | v >> (16 - by));
	}
}

/* Swaps red and blue: D3D's BGRA to RGBA, or back. */
static void es_swap_rb(uint8_t *d, const uint8_t *s, uint32_t n)
{
	for (uint32_t i = 0; i < n; ++i) {
		uint32_t v;

		memcpy(&v, s + 4 * (size_t)i, 4);
		v = (v & 0xFF00FF00u) | (v & 0xFFu) << 16 | (v >> 16 & 0xFFu);
		memcpy(d + 4 * (size_t)i, &v, 4);
	}
}

/* An RGB565 color as bytes, red first. */
static void es_565(uint32_t c, uint8_t out[4])
{
	uint32_t r = c >> 11 & 31, g = c >> 5 & 63, b = c & 31;

	out[0] = (uint8_t)(r << 3 | r >> 2);
	out[1] = (uint8_t)(g << 2 | g >> 4);
	out[2] = (uint8_t)(b << 3 | b >> 2);
	out[3] = 255;
}

/* A DXT color block as 16 RGBA texels. Only DXT1 has the 3-color mode. */
static void es_dxt_color(const uint8_t *s, int dxt1, uint8_t out[64])
{
	uint32_t c0 = s[0] | (uint32_t)s[1] << 8;
	uint32_t c1 = s[2] | (uint32_t)s[3] << 8;
	uint32_t bits = s[4] | (uint32_t)s[5] << 8 | (uint32_t)s[6] << 16 |
			(uint32_t)s[7] << 24;
	uint8_t c[4][4];

	es_565(c0, c[0]);
	es_565(c1, c[1]);
	for (int i = 0; i < 3; ++i) {
		if (c0 > c1 || !dxt1) {
			c[2][i] = (uint8_t)((2 * c[0][i] + c[1][i] + 1) / 3);
			c[3][i] = (uint8_t)((c[0][i] + 2 * c[1][i] + 1) / 3);
		} else {
			c[2][i] = (uint8_t)((c[0][i] + c[1][i]) / 2);
			c[3][i] = 0;
		}
	}
	c[2][3] = 255;
	c[3][3] = c0 > c1 || !dxt1 ? 255 : 0;
	for (int i = 0; i < 16; ++i)
		memcpy(out + 4 * i, c[bits >> (2 * i) & 3], 4);
}

/* DXT3's alpha: 4 bits a texel. */
static void es_dxt3_alpha(const uint8_t *s, uint8_t out[64])
{
	for (int i = 0; i < 16; ++i)
		out[4 * i + 3] =
			(uint8_t)((s[i / 2] >> (4 * (i & 1)) & 15) * 17);
}

/* DXT5's alpha: two ends and 3 bits a texel. */
static void es_dxt5_alpha(const uint8_t *s, uint8_t out[64])
{
	uint32_t a[8] = { s[0], s[1] };
	uint64_t bits = 0;

	for (int i = 0; i < 6; ++i)
		bits |= (uint64_t)s[2 + i] << (8 * i);
	if (a[0] > a[1]) {
		for (uint32_t i = 1; i < 7; ++i)
			a[i + 1] = ((7 - i) * a[0] + i * a[1] + 3) / 7;
	} else {
		for (uint32_t i = 1; i < 5; ++i)
			a[i + 1] = ((5 - i) * a[0] + i * a[1] + 2) / 5;
		a[6] = 0;
		a[7] = 255;
	}
	for (int i = 0; i < 16; ++i)
		out[4 * i + 3] = (uint8_t)a[bits >> (3 * i) & 7];
}

/*
 * Unpacks w x h texels of DXT blocks into tight RGBA8 rows. bytes is a
 * block's size, and alpha5 tells DXT4/5 from DXT2/3 when it is 16.
 */
static void es_dxt_unpack(uint8_t *out, const uint8_t *src, uint32_t pitch,
			  uint32_t w, uint32_t h, uint32_t bytes, int alpha5)
{
	uint8_t px[64];

	for (uint32_t y = 0; y < h; y += 4) {
		const uint8_t *s = src + (size_t)(y / 4) * pitch;
		uint32_t rows = h - y < 4 ? h - y : 4;

		for (uint32_t x = 0; x < w; x += 4, s += bytes) {
			uint32_t cols = w - x < 4 ? w - x : 4;

			es_dxt_color(s + bytes - 8, bytes == 8, px);
			if (bytes == 16 && alpha5)
				es_dxt5_alpha(s, px);
			else if (bytes == 16)
				es_dxt3_alpha(s, px);
			for (uint32_t r = 0; r < rows; ++r)
				memcpy(out + 4 * ((size_t)(y + r) * w + x),
				       px + 16 * r, 4 * (size_t)cols);
		}
	}
}

/* Packs n RGBA8 texels, as glReadPixels gives them, into a D3D format. */
static void es_pack(uint8_t *d, const uint8_t *s, uint32_t n, uint32_t fmt)
{
	uint16_t v;

	if (fmt == F_A8R8G8B8 || fmt == F_X8R8G8B8) {
		es_swap_rb(d, s, n);
		return;
	}
	for (uint32_t i = 0; i < n; ++i, s += 4) {
		switch (fmt) {
		case F_R5G6B5:
			v = (uint16_t)(s[0] >> 3 << 11 | s[1] >> 2 << 5 |
				       s[2] >> 3);
			break;
		case F_X1R5G5B5:
		case F_A1R5G5B5:
			v = (uint16_t)(s[3] >> 7 << 15 | s[0] >> 3 << 10 |
				       s[1] >> 3 << 5 | s[2] >> 3);
			break;
		case F_A4R4G4B4:
			v = (uint16_t)(s[3] >> 4 << 12 | s[0] >> 4 << 8 |
				       s[1] >> 4 << 4 | s[2] >> 4);
			break;
		case F_A8L8:
			v = (uint16_t)(s[0] | s[1] << 8);
			break;
		case F_A8:
		case F_L8:
			d[i] = s[0];
			continue;
		default:
			return;
		}
		memcpy(d + 2 * (size_t)i, &v, 2);
	}
}

/* How GL reads a D3D8 vertex element: components, type, and normalized. */
struct es_elem {
	GLint n;
	GLenum type;
	GLboolean norm;
};

static struct es_elem es_elem(uint32_t type)
{
	switch (type) {
	case GFX_FLOAT1:
		return (struct es_elem){ 1, GL_FLOAT, GL_FALSE };
	case GFX_FLOAT2:
		return (struct es_elem){ 2, GL_FLOAT, GL_FALSE };
	case GFX_FLOAT3:
		return (struct es_elem){ 3, GL_FLOAT, GL_FALSE };
	case GFX_D3DCOLOR:
		return (struct es_elem){ 4, GL_UNSIGNED_BYTE, GL_TRUE };
	case GFX_UBYTE4:
		return (struct es_elem){ 4, GL_UNSIGNED_BYTE, GL_FALSE };
	case GFX_SHORT2:
		return (struct es_elem){ 2, GL_SHORT, GL_FALSE };
	case GFX_SHORT4:
		return (struct es_elem){ 4, GL_SHORT, GL_FALSE };
	default:
		return (struct es_elem){ 4, GL_FLOAT, GL_FALSE };
	}
}

/* --- textures --- */

/*
 * How ES stores a D3D format. A sampled 8888 texture keeps D3D's byte order
 * and swaps red and blue as it is sampled, so uploads need no conversion.
 * Targets can't: the swizzle does not apply to what is drawn.
 */
static GLenum es_tex_format(GfxTex *t, const GLint **sw)
{
	static const GLint BGRA[4] = { GL_BLUE, GL_GREEN, GL_RED, GL_ALPHA };
	static const GLint BGRX[4] = { GL_BLUE, GL_GREEN, GL_RED, GL_ONE };
	static const GLint RGBA[4] = { GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA };
	static const GLint RGBX[4] = { GL_RED, GL_GREEN, GL_BLUE, GL_ONE };

	t->ufmt = GL_RGBA;
	switch (t->fmt) {
	case F_A8R8G8B8:
		*sw = t->swapped ? BGRA : RGBA;
		return GL_RGBA8;
	case F_X8R8G8B8:
		*sw = t->swapped ? BGRX : RGBX;
		return GL_RGBA8;
	case F_X1R5G5B5:
		*sw = RGBX;
		/* fall through */
	case F_A1R5G5B5:
		t->utype = GL_UNSIGNED_SHORT_5_5_5_1;
		t->bpp = 2;
		return GL_RGB5_A1;
	case F_A4R4G4B4:
		t->utype = GL_UNSIGNED_SHORT_4_4_4_4;
		t->bpp = 2;
		return GL_RGBA4;
	}
	return 0;
}

static void es_swizzle(GfxTex *t)
{
	const GLint *sw = NULL;

	es_tex_format(t, &sw);
	st_texture(0, t->target, t->name);
	for (GLenum i = 0; sw && i < 4; ++i)
		gl.TexParameteri(t->target, GL_TEXTURE_SWIZZLE_R + i, sw[i]);
}

/*
 * Uploads what ES can't take as D3D has it. Returns 0 for the formats
 * gfx_tex_upload_rect sends as they are.
 */
static int es_upload(GfxTex *t, GLenum target, uint32_t level, uint32_t x,
		     uint32_t y, uint32_t w, uint32_t h, const uint8_t *src,
		     uint32_t pitch)
{
	int by = t->fmt == F_A4R4G4B4 ? 4 : t->ifmt == GL_RGB5_A1 ? 1 : 0;
	int swap = t->ifmt == GL_RGBA8 && !t->unpack && !t->swapped;
	uint32_t bpp = by ? 2 : 4;
	uint8_t *tmp;

	if (!t->unpack && !by && !swap)
		return 0;
	tmp = (uint8_t *)malloc((size_t)w * h * bpp);
	if (!tmp)
		return 1;
	if (t->unpack)
		es_dxt_unpack(tmp, src, pitch, w, h, t->block,
			      (t->fmt >> 24) >= '4');
	for (uint32_t r = 0; !t->unpack && r < h; ++r) {
		uint8_t *d = tmp + (size_t)r * w * bpp;
		const uint8_t *s = src + (size_t)r * pitch;

		if (by)
			es_rotate16((uint16_t *)(void *)d, s, w, by);
		else
			es_swap_rb(d, s, w);
	}
	gl.TexSubImage2D(target, (GLint)level, (GLint)x, (GLint)y, (GLsizei)w,
			 (GLsizei)h, GL_RGBA, by ? t->utype : GL_UNSIGNED_BYTE,
			 tmp);
	free(tmp);
	return 1;
}

/* Whether glReadPixels can give the texture's texels back. */
static int es_readable(const GfxTex *t)
{
	return !t->block && t->ifmt != GL_RG8_SNORM;
}

/* A level as RGBA8, tight, into out or the bound pack buffer. */
static void es_read_raw(GfxTex *t, uint32_t face, uint32_t level, void *out)
{
	st_read_fbo(fbo_for(t, face, level, NULL));
	gl.ReadPixels(0, 0, (GLsizei)level_dim(t->w, level),
		      (GLsizei)level_dim(t->h, level), GL_RGBA,
		      GL_UNSIGNED_BYTE, out);
}

/* What es_read_raw gave, as D3D's tight rows. */
static void es_from_raw(const GfxTex *t, uint32_t level, void *out,
			const void *raw)
{
	uint32_t n = level_dim(t->w, level) * level_dim(t->h, level);

	if (t->swapped)
		memcpy(out, raw, 4 * (size_t)n);
	else
		es_pack((uint8_t *)out, (const uint8_t *)raw, n, t->fmt);
}

static void es_read_level(GfxTex *t, uint32_t face, uint32_t level, void *out)
{
	uint32_t row, rows = read_rows(t, level, &row);
	size_t n = (size_t)level_dim(t->w, level) * level_dim(t->h, level);
	void *raw = es_readable(t) ? malloc(4 * n) : NULL;

	if (raw) {
		es_read_raw(t, face, level, raw);
		es_from_raw(t, level, out, raw);
	} else {
		memset(out, 0, (size_t)row * rows);
	}
	free(raw);
}

/* A copy between textures of one GL format. */
static void es_copy(GfxTex *src, uint32_t sface, uint32_t slevel, uint32_t sx,
		    uint32_t sy, uint32_t w, uint32_t h, GfxTex *dst,
		    uint32_t dface, uint32_t dlevel, uint32_t dx, uint32_t dy)
{
	if (src->swapped != dst->swapped) {
		if (dst->levels == 1 && dst->layers == 1 && !dx && !dy &&
		    w == dst->w && h == dst->h) {
			/* all of it replaced: it takes the source's order */
			dst->swapped = src->swapped;
			es_swizzle(dst);
		} else {
			uint8_t *px = (uint8_t *)malloc((size_t)w * h * 4);

			if (!px)
				return;
			st_read_fbo(fbo_for(src, sface, slevel, NULL));
			gl.ReadPixels((GLint)sx, (GLint)sy, (GLsizei)w,
				      (GLsizei)h, GL_RGBA, GL_UNSIGNED_BYTE,
				      px);
			es_swap_rb(px, px, w * h);
			st_texture(0, dst->target, dst->name);
			gl.TexSubImage2D(face_target(dst, dface), (GLint)dlevel,
					 (GLint)dx, (GLint)dy, (GLsizei)w,
					 (GLsizei)h, GL_RGBA, GL_UNSIGNED_BYTE,
					 px);
			free(px);
			return;
		}
	}
	if (gl.CopyImageSubData) {
		gl.CopyImageSubData(src->name, src->target, (GLint)slevel,
				    (GLint)sx, (GLint)sy, (GLint)sface,
				    dst->name, dst->target, (GLint)dlevel,
				    (GLint)dx, (GLint)dy, (GLint)dface,
				    (GLsizei)w, (GLsizei)h, 1);
	} else if (es_readable(src)) {
		st_read_fbo(fbo_for(src, sface, slevel, NULL));
		st_texture(0, dst->target, dst->name);
		gl.CopyTexSubImage2D(face_target(dst, dface), (GLint)dlevel,
				     (GLint)dx, (GLint)dy, (GLint)sx, (GLint)sy,
				     (GLsizei)w, (GLsizei)h);
	}
}

/* --- vertices --- */

/* The vertex array as last set. ~0 where nothing is known. */
static struct {
	uint32_t on; /* locations 0 to on - 1 are enabled */
	struct es_attr {
		struct es_elem e;
		GLuint rel, stream;
	} attr[16];
	struct {
		GLuint buf;
		GLintptr off;
		GLsizei stride;
	} stream[GFX_NSTREAMS];
} V;

static void es_forget_buffer(GLuint b)
{
	for (int s = 0; s < GFX_NSTREAMS; ++s)
		if (V.stream[s].buf == b)
			V.stream[s].buf = ~0u;
}

static void es_attr(GLuint at, GLuint stream, struct es_elem e, GLuint rel)
{
	struct es_attr *a = &V.attr[at];

	if (a->e.n == e.n && a->e.type == e.type && a->e.norm == e.norm &&
	    a->rel == rel && a->stream == stream)
		return;
	if (e.type == GL_UNSIGNED_INT)
		gl.VertexAttribIFormat(at, e.n, e.type, rel);
	else
		gl.VertexAttribFormat(at, e.n, e.type, e.norm, rel);
	gl.VertexAttribBinding(at, stream);
	a->e = e;
	a->rel = rel;
	a->stream = stream;
}

static void es_attrs_on(uint32_t n)
{
	for (; V.on < n; ++V.on)
		gl.EnableVertexAttribArray(V.on);
	for (; V.on > n; --V.on)
		gl.DisableVertexAttribArray(V.on - 1);
}

static void es_stream(GLuint s, GLuint buf, GLintptr off, GLsizei stride)
{
	if (V.stream[s].buf == buf && V.stream[s].off == off &&
	    V.stream[s].stride == stride)
		return;
	gl.BindVertexBuffer(s, buf, off, stride);
	V.stream[s].buf = buf;
	V.stream[s].off = off;
	V.stream[s].stride = stride;
}

/*
 * Points the vertex array at a draw's streams: buf[s] holds stream s from
 * byte at[s], and buf[s] 0 is a missing stream, read as zeros.
 *
 * A stream copied for one draw starts at the draw's lowest index, so vertex 0
 * can lie before its buffer. GL wants offsets of 0 or more. The return value
 * is how many vertices all offsets were moved on: the draw takes that much
 * off its indices.
 */
static GLint es_streams(const GfxDraw *d, const GLuint buf[GFX_NSTREAMS],
			const uint32_t at[GFX_NSTREAMS], GLuint zeros)
{
	int64_t low[GFX_NSTREAMS], skip = 0;
	GLuint loc = 0;

	for (int s = 0; s < GFX_NSTREAMS; ++s)
		low[s] = INT64_MAX;
	for (int r = 0; r < GFX_NREGS; ++r) {
		const GfxElem *e = &d->vs.el[r];

		if (e->used && d->u.offset[r] < low[e->stream])
			low[e->stream] = d->u.offset[r];
	}
	for (int r = 0; r < GFX_NREGS && loc < 16; ++r) {
		const GfxElem *e = &d->vs.el[r];

		if (e->used)
			es_attr(loc++, e->stream, es_elem(e->type),
				buf[e->stream] ? (GLuint)(d->u.offset[r] -
							  low[e->stream]) :
						 0);
	}
	es_attrs_on(loc);
	for (int s = 0; s < GFX_NSTREAMS; ++s) {
		int64_t stride = d->u.stride[s];

		if (low[s] == INT64_MAX || !buf[s])
			continue;
		low[s] += at[s] + d->u.vofs * stride;
		if (low[s] < 0 && stride > 0 && -low[s] > skip * stride)
			skip = (-low[s] + stride - 1) / stride;
	}
	for (int s = 0; s < GFX_NSTREAMS; ++s) {
		if (low[s] == INT64_MAX)
			continue;
		if (buf[s])
			es_stream((GLuint)s, buf[s],
				  (GLintptr)(low[s] + skip * d->u.stride[s]),
				  d->u.stride[s]);
		else
			es_stream((GLuint)s, zeros, 0, 0);
	}
	return (GLint)skip;
}

/* The characters' two streams: GfxCharVertex and the texture coordinates. */
static void es_chars_streams(GLuint vb, GLuint uv)
{
	static const struct es_elem F4 = { 4, GL_FLOAT, GL_FALSE };
	static const struct es_elem F2 = { 2, GL_FLOAT, GL_FALSE };
	static const struct es_elem U2 = { 2, GL_UNSIGNED_INT, GL_FALSE };

	for (GLuint i = 0; i < 4; ++i)
		es_attr(i, 0, F4, 16 * i);
	es_attr(4, 0, U2, 64);
	es_attr(5, 1, F2, 0);
	es_attrs_on(6);
	es_stream(0, vb, 0, (GLsizei)sizeof(GfxCharVertex));
	es_stream(1, uv, 0, 8);
}

/* --- device --- */

/* A function of ES 3.2, or of the EXT or OES extension it came from. */
static void *es_proc(int es32, const char *name, const char *ext)
{
	static const char *const KIND[2] = { "EXT", "OES" };
	char s[96];

	if (es32) {
		snprintf(s, sizeof(s), "gl%s", name);
		return gl_proc(s);
	}
	for (int i = 0; i < 2; ++i) {
		snprintf(s, sizeof(s), "GL_%s_%s", KIND[i], ext);
		if (!has_ext(s))
			continue;
		snprintf(s, sizeof(s), "gl%s%s", name, KIND[i]);
		return gl_proc(s);
	}
	return NULL;
}

/*
 * Loads what ES has under other names, and drops what the driver only seems
 * to have: eglGetProcAddress may answer for functions it can't run.
 */
static void es_load(int es32)
{
#define ES_PROC(core, name, ext) \
	(gl.name = (PFN_gl##name)es_proc(core, #name, ext))
	ES_PROC(es32, CopyImageSubData, "copy_image");
	ES_PROC(es32, DrawElementsBaseVertex, "draw_elements_base_vertex");
	ES_PROC(0, BufferStorage, "buffer_storage");
	ES_PROC(0, ClipControl, "clip_control");
	ES_PROC(0, QueryCounter, "disjoint_timer_query");
	ES_PROC(0, GetQueryObjectiv, "disjoint_timer_query");
	ES_PROC(0, GetQueryObjectui64v, "disjoint_timer_query");
#undef ES_PROC
	if (!es32)
		gl.DebugMessageCallback =
			has_ext("GL_KHR_debug") ?
				(PFN_glDebugMessageCallback)gl_proc(
					"glDebugMessageCallbackKHR") :
				NULL;
	gl.PolygonMode = NULL;
	gl.TransformFeedbackVaryings = NULL; /* reads use pack buffers */
}

/* Core functions of desktop GL that ES never has. */
static int es_lacks(const char *name)
{
	static const char *const LACKS[] = {
		"PolygonMode", "GetTexImage", "GetCompressedTexImage",
		"DrawBuffer",  "TexBuffer",   "CopyImageSubData"
	};

	for (size_t i = 0; i < sizeof(LACKS) / sizeof(*LACKS); ++i)
		if (!strcmp(name, LACKS[i]))
			return 1;
	return 0;
}
