/* wld: renderer.c
 *
 * Copyright (c) 2013, 2014 Michael Forney
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "wld-private.h"
#include "pixman.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

void
default_fill_region(struct wld_renderer *renderer, uint32_t color, pixman_region32_t *region)
{
	pixman_box32_t *box;
	int num_boxes;

	box = pixman_region32_rectangles(region, &num_boxes);

	while (num_boxes--) {
		renderer->impl->fill_rectangle(renderer, color, box->x1, box->y1,
		                               box->x2 - box->x1, box->y2 - box->y1);
		++box;
	}
}

void
default_copy_region(struct wld_renderer *renderer, struct buffer *buffer,
                    int32_t dst_x, int32_t dst_y,
                    pixman_region32_t *region)
{
	pixman_box32_t *box;
	int num_boxes;

	box = pixman_region32_rectangles(region, &num_boxes);

	while (num_boxes--) {
		renderer->impl->copy_rectangle(renderer, buffer,
		                               dst_x + box->x1, dst_y + box->y1,
		                               box->x1, box->y1,
		                               box->x2 - box->x1, box->y2 - box->y1);
		++box;
	}
}

static const struct wld_source one_to_one = { 0, 0, 1, 1 };

static void
reset_scale(struct wld_renderer *renderer)
{
	renderer->density = 1;
	renderer->opacity = 1;
	renderer->source = one_to_one;
}

void
renderer_initialize(struct wld_renderer *renderer, const struct wld_renderer_impl *impl)
{
	*((const struct wld_renderer_impl **)&renderer->impl) = impl;
	renderer->target = NULL;
	reset_scale(renderer);
}

EXPORT
bool
wld_set_density(struct wld_renderer *renderer, float density)
{
	if (density != 1 && !renderer->impl->scales)
		return false;
	renderer->density = density;
	return true;
}

EXPORT
void
wld_set_source(struct wld_renderer *renderer, const struct wld_source *source)
{
	renderer->source = source ? *source : one_to_one;
}

EXPORT
void
wld_set_opacity(struct wld_renderer *renderer, float opacity)
{
	renderer->opacity = opacity < 0 ? 0 : opacity > 1 ? 1 : opacity;
}

// the opacity as a mask for pixman, NULL when all of it shows
static pixman_image_t *
veil(struct wld_renderer *renderer)
{
	pixman_color_t c = { 0, 0, 0, (uint16_t)(renderer->opacity * 0xffff + 0.5f) };

	return renderer->opacity < 1 ? pixman_image_create_solid_fill(&c) : NULL;
}

/* for a renderer that copies pixels as they are: what the region shows of a buffer with a source mapping, as a buffer of
 * its own with one pixel a unit. It starts at x, y. NULL when the buffer can be used directly */
static struct wld_buffer *
sampled(struct wld_renderer *renderer, struct wld_buffer *buffer, pixman_region32_t *region, int32_t *x, int32_t *y)
{
	const struct wld_source *s = &renderer->source;
	pixman_box32_t *e = pixman_region32_extents(region);
	int32_t w = e->x2 - e->x1, h = e->y2 - e->y1;
	struct wld_buffer *out;
	int *column;

	if (renderer->impl->scales || (s->x == 0 && s->y == 0 && s->sx == 1 && s->sy == 1) || w <= 0 || h <= 0)
		return NULL;
	renderer->impl->flush(renderer);
	out = wld_create_buffer(wld_pixman_context, w, h, buffer->format, WLD_FLAG_MAP);
	column = malloc((size_t)w * 2 * sizeof(*column));
	if (!out || !column || !wld_map(buffer)) {
		free(column);
		if (out)
			wld_buffer_unreference(out);
		return NULL;
	}
	if (!wld_map(out)) {
		free(column);
		wld_unmap(buffer);
		wld_buffer_unreference(out);
		return NULL;
	}
	// the mean of four points in each unit, which is all of them for a buffer of twice the density
	for (int i = 0; i < w * 2; i++) {
		int c = (int)floorf(s->x + (e->x1 + (i + 0.5f) / 2) * s->sx);

		column[i] = c < 0 ? 0 : c >= (int)buffer->width ? (int)buffer->width - 1 : c;
	}
	for (int j = 0; j < h; j++) {
		uint32_t *dst = (uint32_t *)((uint8_t *)out->map + (size_t)j * out->pitch);
		const uint32_t *row[2];

		for (int k = 0; k < 2; k++) {
			int r = (int)floorf(s->y + (e->y1 + j + (k + 0.5f) / 2) * s->sy);

			r = r < 0 ? 0 : r >= (int)buffer->height ? (int)buffer->height - 1 : r;
			row[k] = (const uint32_t *)((const uint8_t *)buffer->map + (size_t)r * buffer->pitch);
		}
		for (int i = 0; i < w; i++) {
			uint32_t p[4] = { row[0][column[2 * i]], row[0][column[2 * i + 1]], row[1][column[2 * i]], row[1][column[2 * i + 1]] };
			uint32_t rb = 0x20002, ag = 0x20002;

			for (int k = 0; k < 4; k++)
				rb += p[k] & 0xff00ff, ag += p[k] >> 8 & 0xff00ff;
			dst[i] = (rb >> 2 & 0xff00ff) | (ag << 6 & 0xff00ff00);
		}
	}
	free(column);
	wld_unmap(out);
	wld_unmap(buffer);
	*x = e->x1, *y = e->y1;
	return out;
}

EXPORT
void
wld_destroy_renderer(struct wld_renderer *renderer)
{
	renderer->impl->destroy(renderer);
}

EXPORT
uint32_t
wld_capabilities(struct wld_renderer *renderer, struct wld_buffer *buffer)
{
	return renderer->impl->capabilities(renderer, (struct buffer *)buffer);
}

EXPORT
bool
wld_set_target_buffer(struct wld_renderer *renderer, struct wld_buffer *buffer)
{
	if (!renderer->impl->set_target(renderer, (struct buffer *)buffer))
		return false;

	renderer->target = buffer;
	reset_scale(renderer);

	return true;
}

EXPORT
bool
wld_set_target_surface(struct wld_renderer *renderer, struct wld_surface *surface)
{
	struct buffer *back_buffer;

	if (!(back_buffer = surface->impl->back(surface)))
		return false;

	if (!renderer->impl->set_target(renderer, back_buffer))
		return false;

	renderer->target = &back_buffer->base;
	reset_scale(renderer);
	return true;
}

EXPORT
void
wld_fill_rectangle(struct wld_renderer *renderer, uint32_t color,
                   int32_t x, int32_t y, uint32_t width, uint32_t height)
{
	renderer->impl->fill_rectangle(renderer, color, x, y, width, height);
}

EXPORT
void
wld_fill_region(struct wld_renderer *renderer, uint32_t color, pixman_region32_t *region)
{
	renderer->impl->fill_region(renderer, color, region);
}

EXPORT
void
wld_copy_rectangle(struct wld_renderer *renderer,
                   struct wld_buffer *buffer,
                   int32_t dst_x, int32_t dst_y,
                   int32_t src_x, int32_t src_y,
                   uint32_t width, uint32_t height)
{
	renderer->impl->copy_rectangle(renderer, (struct buffer *)buffer,
	                               dst_x, dst_y, src_x, src_y, width, height);
}

EXPORT
void
wld_copy_region(struct wld_renderer *renderer,
                struct wld_buffer *buffer,
                int32_t dst_x, int32_t dst_y, pixman_region32_t *region)
{
	int32_t x, y;
	struct wld_buffer *plain = sampled(renderer, buffer, region, &x, &y);

	if (plain) {
		pixman_region32_translate(region, -x, -y);
		renderer->impl->copy_region(renderer, (struct buffer *)plain, dst_x + x, dst_y + y, region);
		pixman_region32_translate(region, x, y);
		renderer->impl->flush(renderer);
		wld_buffer_unreference(plain);
		return;
	}
	renderer->impl->copy_region(renderer, (struct buffer *)buffer,
	                            dst_x, dst_y, region);
}

EXPORT
void
wld_blend_region(struct wld_renderer *renderer, struct wld_buffer *buffer,
                 int32_t dst_x, int32_t dst_y, pixman_region32_t *region)
{
	pixman_image_t *src = NULL, *dst = NULL;
	pixman_region32_t clip;
	pixman_box32_t *extents;

	if (!renderer->target || !pixman_region32_not_empty(region))
		return;
	if (renderer->impl->blend_region) {
		renderer->impl->blend_region(renderer, (struct buffer *)buffer,
		                             dst_x, dst_y, region);
		return;
	}

	int32_t x, y;
	struct wld_buffer *plain = sampled(renderer, buffer, region, &x, &y);

	if (plain) {
		struct wld_source source = renderer->source;

		renderer->source = one_to_one;
		pixman_region32_translate(region, -x, -y);
		wld_blend_region(renderer, plain, dst_x + x, dst_y + y, region);
		pixman_region32_translate(region, x, y);
		renderer->source = source;
		wld_buffer_unreference(plain);
		return;
	}

	/* Complete accelerator writes before accessing the buffers on the CPU. */
	renderer->impl->flush(renderer);
	if (!wld_map(buffer))
		return;
	if (!wld_map(renderer->target))
		goto unmap_src;

	src = pixman_image_create_bits(format_wld_to_pixman(buffer->format),
	                               buffer->width, buffer->height,
	                               buffer->map, buffer->pitch);
	dst = pixman_image_create_bits(format_wld_to_pixman(renderer->target->format),
	                               renderer->target->width,
	                               renderer->target->height,
	                               renderer->target->map,
	                               renderer->target->pitch);
	if (!src || !dst)
		goto destroy;

	pixman_region32_init(&clip);
	pixman_region32_copy(&clip, region);
	pixman_region32_translate(&clip, dst_x, dst_y);
	extents = pixman_region32_extents(region);
	pixman_image_set_clip_region32(dst, &clip);
	pixman_image_t *through = veil(renderer);
	pixman_image_composite32(PIXMAN_OP_OVER, src, through, dst,
	                         extents->x1, extents->y1, 0, 0,
	                         extents->x1 + dst_x, extents->y1 + dst_y,
	                         extents->x2 - extents->x1,
	                         extents->y2 - extents->y1);
	if (through)
		pixman_image_unref(through);
	pixman_region32_fini(&clip);

destroy:
	if (src)
		pixman_image_unref(src);
	if (dst)
		pixman_image_unref(dst);
	wld_unmap(renderer->target);
unmap_src:
	wld_unmap(buffer);
}


/* one horizontal box pass of the given radius over a w x h block of 32-bit pixels, in place via tmp */
static void
box_pass_h(uint32_t *px, uint32_t *tmp, int w, int h, int stride, int r)
{
	for (int y = 0; y < h; y++) {
		uint32_t *row = px + (size_t)y * stride;
		uint32_t sum[4] = { 0, 0, 0, 0 };
		int n = 2 * r + 1;

		for (int i = -r; i <= r; i++) {
			uint32_t p = row[i < 0 ? 0 : i >= w ? w - 1 : i];

			for (int c = 0; c < 4; c++)
				sum[c] += (p >> (8 * c)) & 0xff;
		}
		for (int x = 0; x < w; x++) {
			uint32_t in = row[x + r + 1 >= w ? w - 1 : x + r + 1];
			uint32_t out = row[x - r < 0 ? 0 : x - r];

			tmp[x] = (sum[0] / n) | (sum[1] / n) << 8 | (sum[2] / n) << 16 | (sum[3] / n) << 24;
			for (int c = 0; c < 4; c++)
				sum[c] += ((in >> (8 * c)) & 0xff) - ((out >> (8 * c)) & 0xff);
		}
		memcpy(row, tmp, (size_t)w * 4);
	}
}

/* vertical pass, done as a horizontal pass on a transposed copy */
static void
box_pass_v(uint32_t *px, uint32_t *tmp, uint32_t *col, int w, int h, int stride, int r)
{
	for (int x = 0; x < w; x++) {
		for (int y = 0; y < h; y++)
			col[y] = px[(size_t)y * stride + x];
		box_pass_h(col, tmp, h, 1, h, r);
		for (int y = 0; y < h; y++)
			px[(size_t)y * stride + x] = col[y];
	}
}

/* the CPU fallback: three box passes each way approximate a gaussian, on the region's extents
 * padded by the radius, then only pixels inside the region are written back */
static uint32_t mix_pixels(uint32_t a, uint32_t b, uint32_t w);

static void
blur_in_memory(struct wld_renderer *renderer, pixman_region32_t *region, uint32_t radius,
               pixman_image_t *mask, int32_t mask_x, int32_t mask_y)
{
	struct wld_buffer *t = renderer->target;
	pixman_box32_t *e;
	int x0, y0, x1, y1, w, h, r;
	uint32_t *block, *tmp, *col;

	renderer->impl->flush(renderer);
	if (!wld_map(t))
		return;
	r = (int)radius / 3 > 0 ? (int)radius / 3 : 1;
	e = pixman_region32_extents(region);
	x0 = e->x1 - (int)radius, y0 = e->y1 - (int)radius;
	x1 = e->x2 + (int)radius, y1 = e->y2 + (int)radius;
	x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
	x1 = x1 > (int)t->width ? (int)t->width : x1, y1 = y1 > (int)t->height ? (int)t->height : y1;
	w = x1 - x0, h = y1 - y0;
	block = w > 0 && h > 0 ? malloc((size_t)w * h * 4) : NULL;
	tmp = malloc((size_t)(w > h ? w : h) * 4);
	col = malloc((size_t)h * 4);
	if (block && tmp && col) {
		for (int y = 0; y < h; y++)
			memcpy(block + (size_t)y * w, (uint8_t *)t->map + (size_t)(y0 + y) * t->pitch + (size_t)x0 * 4, (size_t)w * 4);
		for (int k = 0; k < 3; k++) {
			box_pass_h(block, tmp, w, h, w, r);
			box_pass_v(block, tmp, col, w, h, w, r);
		}
		int n;
		pixman_box32_t *b = pixman_region32_rectangles(region, &n);

		for (int i = 0; i < n; i++) {
			int bx0 = b[i].x1 < x0 ? x0 : b[i].x1, bx1 = b[i].x2 > x1 ? x1 : b[i].x2;
			int by0 = b[i].y1 < y0 ? y0 : b[i].y1, by1 = b[i].y2 > y1 ? y1 : b[i].y2;

			for (int y = by0; y < by1 && bx1 > bx0; y++) {
				uint32_t *to = (uint32_t *)((uint8_t *)t->map + (size_t)y * t->pitch);
				const uint32_t *from = block + (size_t)(y - y0) * w - x0;
				int my = y - mask_y;

				if (!mask) {
					memcpy(to + bx0, from + bx0, (size_t)(bx1 - bx0) * 4);
					continue;
				}
				if (my < 0 || my >= pixman_image_get_height(mask))
					continue;
				const uint8_t *cover = (const uint8_t *)pixman_image_get_data(mask) + my * pixman_image_get_stride(mask);
				int from_x = bx0 > mask_x ? bx0 : mask_x, to_x = mask_x + pixman_image_get_width(mask);

				for (int x = from_x; x < bx1 && x < to_x; x++) {
					uint32_t c = cover[x - mask_x];

					to[x] = mix_pixels(to[x], from[x], c + (c >> 7));
				}
			}
		}
	}
	free(block);
	free(tmp);
	free(col);
	wld_unmap(t);
}

EXPORT
void
wld_blur_region(struct wld_renderer *renderer, pixman_region32_t *region, uint32_t radius)
{
	if (!renderer->target || !pixman_region32_not_empty(region) || radius == 0)
		return;
	if (renderer->impl->blur_region)
		renderer->impl->blur_region(renderer, region, radius);
	else
		blur_in_memory(renderer, region, radius, NULL, 0, 0);
}


// mixes two pixels, w of 256 parts from b
static uint32_t
mix_pixels(uint32_t a, uint32_t b, uint32_t w)
{
	uint32_t rb = ((a & 0xff00ff) * (256 - w) + (b & 0xff00ff) * w) >> 8 & 0xff00ff;
	uint32_t ag = ((a >> 8 & 0xff00ff) * (256 - w) + (b >> 8 & 0xff00ff) * w) & 0xff00ff00;

	return rb | ag;
}

// the buffer pixel a target pixel shows and how much of the next one, 0 away from an edge between two
static inline int
scaled_source(int32_t d, float scale, uint32_t size, uint32_t *weight)
{
	float t = (d + 0.5f) / scale - 0.5f, i = floorf(t);
	float f = (t - i - 0.5f) * scale + 0.5f;

	if (i < 0 || i >= (int)size - 1) {
		*weight = 0;
		return i < 0 ? 0 : (int)size - 1;
	}
	*weight = f <= 0 ? 0 : f >= 1 ? 256 : (uint32_t)(f * 256);
	if (*weight == 256) {
		*weight = 0;
		return (int)i + 1;
	}
	return (int)i;
}

static inline uint32_t
over_pixel(uint32_t d, uint32_t s)
{
	uint32_t inv = 256 - ((s >> 24) + (s >> 31));
	uint32_t rb = ((d & 0xff00ff) * inv >> 8) & 0xff00ff, ag = ((d >> 8 & 0xff00ff) * inv) & 0xff00ff00;

	return s + (rb | ag);
}

// a turned display is drawn a pixel at a time, from memory
static bool
draw_turned(struct wld_buffer *t, struct wld_buffer *buffer, float scale, int32_t offset_x, int32_t offset_y,
            pixman_region32_t *region, bool blend, int transform)
{
	int32_t w = transform & 1 ? (int32_t)t->height : (int32_t)t->width, h = transform & 1 ? (int32_t)t->width : (int32_t)t->height;
	// one upright pixel to the right, on the display
	ptrdiff_t across = transform == 1 ? -(ptrdiff_t)(t->pitch / 4) : transform == 2 ? -1 : (ptrdiff_t)(t->pitch / 4);
	int *index = malloc((size_t)w * 2 * sizeof(*index)), *weight = index + w, n;
	pixman_region32_t inside;
	pixman_box32_t *b;

	if (!index)
		return false;
	for (int32_t x = 0; x < w; x++) {
		uint32_t part;

		index[x] = scaled_source(x + offset_x, scale, buffer->width, &part);
		weight[x] = (int)part;
	}
	pixman_region32_init(&inside);
	pixman_region32_intersect_rect(&inside, region, 0, 0, w, h);
	b = pixman_region32_rectangles(&inside, &n);
	for (int i = 0; i < n; i++) {
		for (int32_t y = b[i].y1; y < b[i].y2; y++) {
			uint32_t wy;
			int sy = scaled_source(y + offset_y, scale, buffer->height, &wy);
			const uint32_t *src = (const uint32_t *)((uint8_t *)buffer->map + (size_t)sy * buffer->pitch);
			const uint32_t *below = wy ? (const uint32_t *)((const uint8_t *)src + buffer->pitch) : src;
			pixman_box32_t at = wld_turn_box((pixman_box32_t){ b[i].x1, y, b[i].x1 + 1, y + 1 }, transform, w, h);
			uint32_t *dst = (uint32_t *)((uint8_t *)t->map + (size_t)at.y1 * t->pitch) + at.x1;

			for (int32_t x = b[i].x1; x < b[i].x2; x++, dst += across) {
				int sx = index[x];
				uint32_t p = weight[x] ? mix_pixels(src[sx], src[sx + 1], weight[x]) : src[sx];

				if (wy)
					p = mix_pixels(p, weight[x] ? mix_pixels(below[sx], below[sx + 1], weight[x]) : below[sx], wy);
				if (!blend)
					*dst = p;
				else if (p)
					*dst = over_pixel(*dst, p);
			}
		}
	}
	pixman_region32_fini(&inside);
	free(index);
	return true;
}

EXPORT
bool
wld_draw_scaled(struct wld_renderer *renderer, struct wld_buffer *buffer, float scale,
                int32_t offset_x, int32_t offset_y, pixman_region32_t *region, bool blend)
{
	return wld_draw_turned(renderer, buffer, scale, offset_x, offset_y, region, blend, 0);
}

EXPORT
bool
wld_draw_turned(struct wld_renderer *renderer, struct wld_buffer *buffer, float scale,
                int32_t offset_x, int32_t offset_y, pixman_region32_t *region, bool blend, int transform)
{
	struct wld_buffer *t = renderer->target;
	pixman_region32_t inside;
	pixman_box32_t *b;
	uint32_t *line;
	int *index, n;

	if (!t || !buffer || buffer->width == 0 || buffer->height == 0 || !(scale > 0))
		return false;
	if (renderer->impl->draw_scaled)
		return renderer->impl->draw_scaled(renderer, (struct buffer *)buffer, scale, offset_x, offset_y, region, blend, transform);

	renderer->impl->flush(renderer);
	if (!wld_map(buffer))
		return false;
	if (!wld_map(t)) {
		wld_unmap(buffer);
		return false;
	}
	if (transform) {
		bool turned = draw_turned(t, buffer, scale, offset_x, offset_y, region, blend, transform);

		wld_unmap(t);
		wld_unmap(buffer);
		return turned;
	}
	// one scaled line and, per target column, the buffer column and its weight
	line = malloc((size_t)t->width * 4);
	index = malloc((size_t)t->width * 2 * sizeof(*index));
	pixman_region32_init(&inside);
	pixman_region32_intersect_rect(&inside, region, 0, 0, t->width, t->height);
	b = pixman_region32_rectangles(&inside, &n);
	for (int i = 0; line && index && i < n; i++) {
		int w = b[i].x2 - b[i].x1, last = -1;
		int *weight = index + t->width;
		uint32_t wx, wy;

		for (int x = 0; x < w; x++) {
			index[x] = scaled_source(b[i].x1 + x + offset_x, scale, buffer->width, &wx);
			weight[x] = (int)wx;
		}
		for (int y = b[i].y1; y < b[i].y2; y++) {
			int sy = scaled_source(y + offset_y, scale, buffer->height, &wy);
			const uint32_t *src = (const uint32_t *)((uint8_t *)buffer->map + (size_t)sy * buffer->pitch);
			uint32_t *dst = (uint32_t *)((uint8_t *)t->map + (size_t)y * t->pitch) + b[i].x1;

			// a magnified pixel is several lines tall, they are all the same
			if (wy || sy != last) {
				const uint32_t *below = wy ? (const uint32_t *)((const uint8_t *)src + buffer->pitch) : src;

				for (int x = 0; x < w; x++) {
					int sx = index[x];
					uint32_t p = weight[x] ? mix_pixels(src[sx], src[sx + 1], weight[x]) : src[sx];

					if (wy)
						p = mix_pixels(p, weight[x] ? mix_pixels(below[sx], below[sx + 1], weight[x]) : below[sx], wy);
					line[x] = p;
				}
				last = wy ? -1 : sy;
			}
			if (!blend) {
				memcpy(dst, line, (size_t)w * 4);
				continue;
			}
			for (int x = 0; x < w; x++)
				if (line[x])
					dst[x] = over_pixel(dst[x], line[x]);
		}
	}
	bool ok = line && index;

	pixman_region32_fini(&inside);
	free(line);
	free(index);
	wld_unmap(t);
	wld_unmap(buffer);
	return ok;
}

/* https://en.wikipedia.org/wiki/Midpoint_circle_algorithm */
static void
circle_points(struct wld_renderer *renderer, uint32_t color,
			 int32_t x1, int32_t y1, int32_t x2, int32_t y2, bool fill)
{
	/* hacky */
	if (fill) {
		renderer->impl->fill_rectangle(renderer, color, x1-x2, y1+y2, 2*x2 + 1, 1);
		renderer->impl->fill_rectangle(renderer, color, x1-x2, y1-y2, 2*x2 + 1, 1);
		renderer->impl->fill_rectangle(renderer, color, x1-y2, y1+x2, 2*y2 + 1, 1);
		renderer->impl->fill_rectangle(renderer, color, x1-y2, y1-x2, 2*y2 + 1, 1);
	}
	
	else {
		renderer->impl->fill_rectangle(renderer, color, x1+x2, y1+y2, 1, 1);
		renderer->impl->fill_rectangle(renderer, color, x1-x2, y1+y2, 1, 1);
		renderer->impl->fill_rectangle(renderer, color, x1+x2, y1-y2, 1, 1);
		renderer->impl->fill_rectangle(renderer, color, x1-x2, y1-y2, 1, 1);
		renderer->impl->fill_rectangle(renderer, color, x1+y2, y1+x2, 1, 1);
		renderer->impl->fill_rectangle(renderer, color, x1-y2, y1+x2, 1, 1);
		renderer->impl->fill_rectangle(renderer, color, x1+y2, y1-x2, 1, 1);
		renderer->impl->fill_rectangle(renderer, color, x1-y2, y1-x2, 1, 1);
	}
}

EXPORT
void
wld_draw_circle(struct wld_renderer *renderer, uint32_t color, 
				int32_t x, int32_t y, uint32_t r, bool fill)
{
	int32_t x1 = 0, y1 = r;
	int32_t d = 3 - 2 * r;
	circle_points(renderer, color, x, y, x1, y1, fill);

	while (y1 >= x1) {
		if (d > 0) {
			y1--;
			d = d + 4 * (x1 - y1) + 10;
		}
		else
			d = d + 4 * x1 + 6;

		x1++;

		circle_points(renderer, color, x, y, x1, y1, fill);
	}
}

EXPORT
void
wld_draw_line(struct wld_renderer *renderer, uint32_t color,
			 int32_t x1, int32_t y1, int32_t x2, int32_t y2)
{
	int32_t dx = abs(x2-x1),  sx = x1<x2 ? 1 : -1;
	int32_t dy = -abs(y2-y1), sy = y1<y2 ? 1 : -1;
	int32_t err = dx+dy, e2;

	while(true) {
		renderer->impl->fill_rectangle(renderer, color, x1, y1, 1, 1);

		if (x1==x2 && y1==y2)
			break;
		
		e2 = 2*err;
		
		if (e2 >= dy) {
			err += dy;
			x1 += sx;
		}

		if (e2 <= dx) {
			err += dx;
			y1 += sy;
		}
	}
}

EXPORT
void
wld_draw_text(struct wld_renderer *renderer,
              struct wld_font *font_base, uint32_t color,
              int32_t x, int32_t y, const char *text, uint32_t length,
              struct wld_extents *extents)
{
	struct font *font = (void *)font_base;

	renderer->impl->draw_text(renderer, font, color, x, y, text, length,
	                          extents);
}

EXPORT
void
wld_flush(struct wld_renderer *renderer)
{
	renderer->impl->flush(renderer);
	if (renderer->target && ((struct buffer *)renderer->target)->base.impl->flush)
		((struct buffer *)renderer->target)->base.impl->flush(
		    (struct buffer *)renderer->target);
	renderer->impl->set_target(renderer, NULL);
	renderer->target = NULL;
}

// distance from a point to a rounded rectangle, negative inside
static float
rounded_rect_distance(float px, float py, float w, float h, float r)
{
	float qx = fabsf(px - w / 2) - (w / 2 - r), qy = fabsf(py - h / 2) - (h / 2 - r);
	float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
	float inside = qx > qy ? qx : qy;

	return sqrtf(ox * ox + oy * oy) + (inside < 0 ? inside : 0) - r;
}

// one alpha mask per size, windows keep their size for many frames
struct mask_cache {
	pixman_image_t *image;
	uint32_t w, h, radius, blur;
	// a shadow with nothing under the rectangle that throws it, which is this far above the shadow
	bool hole;
	int32_t offset;
	unsigned generation;
};

static unsigned mask_generation;

#define MASK_CACHE_SIZE 8

static pixman_image_t *
cached_mask(struct mask_cache *caches, uint32_t w, uint32_t h, uint32_t radius, uint32_t blur, uint8_t alpha,
            bool hole, int32_t offset, unsigned *generation)
{
	static unsigned next;
	struct mask_cache *cache = NULL;
	uint32_t margin = blur, mw = w + 2 * margin, mh = h + 2 * margin;
	uint8_t *bits;
	int stride;

	// a few windows of different sizes share the cache, the oldest entry makes way
	for (int i = 0; i < MASK_CACHE_SIZE; i++) {
		if (caches[i].image && caches[i].w == w && caches[i].h == h && caches[i].radius == radius && caches[i].blur == blur &&
		    caches[i].hole == hole && (!hole || caches[i].offset == offset)) {
			*generation = caches[i].generation;
			return caches[i].image;
		}
	}
	cache = &caches[next++ % MASK_CACHE_SIZE];
	if (cache->image)
		pixman_image_unref(cache->image);
	cache->image = pixman_image_create_bits(PIXMAN_a8, mw, mh, NULL, 0);
	if (!cache->image)
		return NULL;
	bits = (uint8_t *)pixman_image_get_data(cache->image);
	stride = pixman_image_get_stride(cache->image);
	// away from the edges a row is like the one above, and a pixel like the one before
	uint32_t edge = margin + radius + blur / 2 + (uint32_t)abs(offset) + 2;
	for (uint32_t y = 0; y < mh; y++) {
		if (y > edge && y + edge < mh) {
			memcpy(bits + y * stride, bits + (y - 1) * stride, mw);
			continue;
		}
		for (uint32_t x = 0; x < mw; x++) {
			if (x > edge && x + edge < mw) {
				uint32_t same = mw - edge - x;

				memset(bits + y * stride + x, bits[y * stride + x - 1], same);
				x += same - 1;
				continue;
			}
			float d = rounded_rect_distance(x + 0.5f - margin, y + 0.5f - margin, w, h, radius);
			float a;

			// a hard edge antialiased over a pixel, or a soft falloff across the blur width
			if (blur == 0)
				a = d <= -0.5f ? 1 : d >= 0.5f ? 0 : 0.5f - d;
			else {
				float t = (d + blur / 2.0f) / blur;

				t = t < 0 ? 0 : t > 1 ? 1 : t;
				a = 1 - t * t * (3 - 2 * t);
			}
			if (hole) {
				d = rounded_rect_distance(x + 0.5f - margin, y + 0.5f - margin + offset, w, h, radius);
				a *= d <= -0.5f ? 0 : d >= 0.5f ? 1 : 0.5f + d;
			}
			bits[y * stride + x] = (uint8_t)(a * alpha + 0.5f);
		}
	}
	cache->w = w, cache->h = h, cache->radius = radius, cache->blur = blur;
	cache->hole = hole, cache->offset = offset;
	cache->generation = *generation = ++mask_generation;
	return cache->image;
}

static pixman_image_t *
target_image(struct wld_renderer *renderer)
{
	return pixman_image_create_bits(format_wld_to_pixman(renderer->target->format),
	                                renderer->target->width, renderer->target->height,
	                                renderer->target->map, renderer->target->pitch);
}

void
wld_blend_region_rounded(struct wld_renderer *renderer, struct wld_buffer *buffer,
                         int32_t dst_x, int32_t dst_y, pixman_region32_t *region,
                         int32_t x, int32_t y, uint32_t w, uint32_t h, uint32_t radius)
{
	static struct mask_cache cache[MASK_CACHE_SIZE];
	pixman_image_t *src, *dst, *mask;
	pixman_region32_t clip;
	pixman_box32_t *extents;

	unsigned generation;

	if (!renderer->target || !pixman_region32_not_empty(region))
		return;
	if (renderer->impl->blend_region_mask) {
		float d = renderer->density;
		int32_t left = (int32_t)floorf(x * d + 0.5f), top = (int32_t)floorf(y * d + 0.5f);

		// as many pixels as the window has on the display, so the corners are as smooth as it can show
		mask = cached_mask(cache, (uint32_t)((int32_t)floorf((x + (int32_t)w) * d + 0.5f) - left),
		                   (uint32_t)((int32_t)floorf((y + (int32_t)h) * d + 0.5f) - top), (uint32_t)lroundf(radius * d),
		                   0, 255, false, 0, &generation);
		if (mask)
			renderer->impl->blend_region_mask(renderer, (struct buffer *)buffer, dst_x, dst_y, region, mask, generation, left, top);
		return;
	}

	int32_t sx, sy;
	struct wld_buffer *plain = sampled(renderer, buffer, region, &sx, &sy);

	if (plain) {
		struct wld_source source = renderer->source;

		renderer->source = one_to_one;
		pixman_region32_translate(region, -sx, -sy);
		wld_blend_region_rounded(renderer, plain, dst_x + sx, dst_y + sy, region, x, y, w, h, radius);
		pixman_region32_translate(region, sx, sy);
		renderer->source = source;
		wld_buffer_unreference(plain);
		return;
	}
	renderer->impl->flush(renderer);
	if (!wld_map(buffer) || !wld_map(renderer->target))
		return;
	mask = cached_mask(cache, w, h, radius, 0, 255, false, 0, &generation);
	src = pixman_image_create_bits(format_wld_to_pixman(buffer->format), buffer->width, buffer->height,
	                               buffer->map, buffer->pitch);
	dst = target_image(renderer);
	if (mask && src && dst) {
		pixman_region32_init(&clip);
		pixman_region32_copy(&clip, region);
		pixman_region32_translate(&clip, dst_x, dst_y);
		pixman_image_set_clip_region32(dst, &clip);
		extents = pixman_region32_extents(region);
		pixman_image_t *through = veil(renderer), *part = NULL;
		int32_t px = 0, py = 0;
		// one mask at a time: the faded window first, then its corners
		if (through && (part = pixman_image_create_bits(PIXMAN_a8r8g8b8, extents->x2 - extents->x1, extents->y2 - extents->y1, NULL, 0))) {
			px = extents->x1, py = extents->y1;
			pixman_image_composite32(PIXMAN_OP_SRC, src, through, part, px, py, 0, 0, 0, 0, extents->x2 - px, extents->y2 - py);
		}
		pixman_image_composite32(PIXMAN_OP_OVER, part ? part : src, mask, dst, extents->x1 - px, extents->y1 - py,
		                         extents->x1 + dst_x - x, extents->y1 + dst_y - y,
		                         extents->x1 + dst_x, extents->y1 + dst_y,
		                         extents->x2 - extents->x1, extents->y2 - extents->y1);
		if (part)
			pixman_image_unref(part);
		if (through)
			pixman_image_unref(through);
		pixman_region32_fini(&clip);
	}
	if (src)
		pixman_image_unref(src);
	if (dst)
		pixman_image_unref(dst);
	wld_unmap(renderer->target);
	wld_unmap(buffer);
}

// mask may be NULL. Its place is in target pixels, the region's in units
static void
fill_through(struct wld_renderer *renderer, uint32_t color, pixman_region32_t *region, int32_t x, int32_t y, uint32_t w,
             uint32_t h, pixman_image_t *mask, unsigned generation, int32_t mask_x, int32_t mask_y)
{
	pixman_color_t c = { ((color >> 16) & 255) * 257, ((color >> 8) & 255) * 257, (color & 255) * 257, (color >> 24) * 257 };
	pixman_region32_t part;
	pixman_image_t *solid, *dst;

	pixman_region32_init(&part);
	pixman_region32_intersect_rect(&part, region, x, y, w, h);
	if (!pixman_region32_not_empty(&part)) {
		pixman_region32_fini(&part);
		return;
	}
	if (renderer->impl->fill_region_mask) {
		renderer->impl->fill_region_mask(renderer, color, &part, mask, generation, mask_x, mask_y, 1);
	} else {
		renderer->impl->flush(renderer);
		if (wld_map(renderer->target)) {
			solid = pixman_image_create_solid_fill(&c);
			dst = target_image(renderer);
			if (solid && dst) {
				pixman_image_set_clip_region32(dst, &part);
				pixman_image_composite32(PIXMAN_OP_OVER, solid, mask, dst, 0, 0, x - mask_x, y - mask_y, x, y, w, h);
			}
			if (solid)
				pixman_image_unref(solid);
			if (dst)
				pixman_image_unref(dst);
			wld_unmap(renderer->target);
		}
	}
	pixman_region32_fini(&part);
}

// the corners are the quarters of one small disc, so a rectangle that grows needs no new mask for each size
void
wld_fill_rounded(struct wld_renderer *renderer, uint32_t color, pixman_region32_t *region, int32_t x, int32_t y,
                 uint32_t w, uint32_t h, uint32_t radius)
{
	static struct mask_cache cache[MASK_CACHE_SIZE];
	float d = renderer->impl->fill_region_mask ? renderer->density : 1;
	uint32_t r = radius * 2 > w ? w / 2 : radius * 2 > h ? h / 2 : radius;
	int32_t right = x + (int32_t)w, bottom = y + (int32_t)h, size = (int32_t)lroundf(2 * r * d);
	int32_t left_px = (int32_t)floorf(x * d + 0.5f), top_px = (int32_t)floorf(y * d + 0.5f);
	int32_t right_px = (int32_t)floorf(right * d + 0.5f), bottom_px = (int32_t)floorf(bottom * d + 0.5f);
	pixman_image_t *disc;
	unsigned generation;

	if (!renderer->target || w == 0 || h == 0)
		return;
	fill_through(renderer, color, region, x, y + (int32_t)r, w, h - 2 * r, NULL, 0, 0, 0);
	if (r == 0)
		return;
	fill_through(renderer, color, region, x + (int32_t)r, y, w - 2 * r, r, NULL, 0, 0, 0);
	fill_through(renderer, color, region, x + (int32_t)r, bottom - (int32_t)r, w - 2 * r, r, NULL, 0, 0, 0);
	disc = cached_mask(cache, (uint32_t)size, (uint32_t)size, (uint32_t)size / 2, 0, 255, false, 0, &generation);
	if (!disc)
		return;
	for (int i = 0; i < 4; i++) {
		bool east = i & 1, south = i & 2;

		fill_through(renderer, color, region, east ? right - (int32_t)r : x, south ? bottom - (int32_t)r : y, r, r, disc,
		             generation, east ? right_px - size : left_px, south ? bottom_px - size : top_px);
	}
}

static void
draw_shadow(struct wld_renderer *renderer, pixman_region32_t *region, int32_t x, int32_t y,
            uint32_t w, uint32_t h, uint32_t radius, uint32_t blur, int32_t offset_y, uint8_t alpha, bool hole)
{
	static struct mask_cache cache[MASK_CACHE_SIZE];
	pixman_color_t black = { 0, 0, 0, (uint16_t)(renderer->opacity * 0xffff + 0.5f) };
	pixman_image_t *solid, *dst, *mask;

	unsigned generation;

	if (!renderer->target || !pixman_region32_not_empty(region) || w == 0 || h == 0)
		return;
	if (renderer->impl->fill_region_mask) {
		float d = renderer->density;

		if (hole && d != 1) {
			// the hole's edge is sharp, so the mask has the display's own pixels
			int32_t left = (int32_t)floorf(x * d + 0.5f), top = (int32_t)floorf(y * d + 0.5f);
			int32_t pw = (int32_t)floorf((x + (int32_t)w) * d + 0.5f) - left;
			int32_t ph = (int32_t)floorf((y + (int32_t)h) * d + 0.5f) - top;
			int32_t soft = (int32_t)lroundf(blur * d), down = (int32_t)lroundf(offset_y * d);

			mask = cached_mask(cache, (uint32_t)pw, (uint32_t)ph, (uint32_t)lroundf(radius * d), (uint32_t)soft, alpha,
			                   true, down, &generation);
			if (mask)
				renderer->impl->fill_region_mask(renderer, 0xff000000, region, mask, generation,
				                                 left - soft, top - soft + down, 1);
			return;
		}
		mask = cached_mask(cache, w, h, radius, blur, alpha, hole, offset_y, &generation);
		if (mask)
			renderer->impl->fill_region_mask(renderer, 0xff000000, region, mask, generation,
			                                 (x - (int32_t)blur) * d, (y - (int32_t)blur + offset_y) * d, d);
		return;
	}
	renderer->impl->flush(renderer);
	if (!wld_map(renderer->target))
		return;
	mask = cached_mask(cache, w, h, radius, blur, alpha, hole, offset_y, &generation);
	solid = pixman_image_create_solid_fill(&black);
	dst = target_image(renderer);
	if (mask && solid && dst) {
		pixman_image_set_clip_region32(dst, region);
		pixman_image_composite32(PIXMAN_OP_OVER, solid, mask, dst, 0, 0, 0, 0,
		                         x - (int32_t)blur, y - (int32_t)blur + offset_y, w + 2 * blur, h + 2 * blur);
	}
	if (solid)
		pixman_image_unref(solid);
	if (dst)
		pixman_image_unref(dst);
	wld_unmap(renderer->target);
}

void
wld_draw_shadow(struct wld_renderer *renderer, pixman_region32_t *region, int32_t x, int32_t y,
                uint32_t w, uint32_t h, uint32_t radius, uint32_t blur, int32_t offset_y, uint8_t alpha)
{
	draw_shadow(renderer, region, x, y, w, h, radius, blur, offset_y, alpha, false);
}

void
wld_draw_shadow_around(struct wld_renderer *renderer, pixman_region32_t *region, int32_t x, int32_t y,
                       uint32_t w, uint32_t h, uint32_t radius, uint32_t blur, int32_t offset_y, uint8_t alpha)
{
	draw_shadow(renderer, region, x, y, w, h, radius, blur, offset_y, alpha, true);
}

void
wld_blur_region_rounded(struct wld_renderer *renderer, pixman_region32_t *region, uint32_t radius,
                        int32_t x, int32_t y, uint32_t w, uint32_t h, uint32_t corner)
{
	static struct mask_cache cache[MASK_CACHE_SIZE];
	pixman_image_t *mask;
	unsigned generation;

	if (!renderer->target || !pixman_region32_not_empty(region) || radius == 0 || w == 0 || h == 0)
		return;
	corner = corner * 2 > w ? w / 2 : corner;
	corner = corner * 2 > h ? h / 2 : corner;
	if (corner == 0) {
		wld_blur_region(renderer, region, radius);
	} else if (renderer->impl->blur_region_mask) {
		float d = renderer->density;
		int32_t left = (int32_t)floorf(x * d + 0.5f), top = (int32_t)floorf(y * d + 0.5f);

		mask = cached_mask(cache, (uint32_t)((int32_t)floorf((x + (int32_t)w) * d + 0.5f) - left),
		                   (uint32_t)((int32_t)floorf((y + (int32_t)h) * d + 0.5f) - top), (uint32_t)lroundf(corner * d),
		                   0, 255, false, 0, &generation);
		if (mask)
			renderer->impl->blur_region_mask(renderer, region, radius, mask, generation, left, top);
	} else if (renderer->impl->blur_region) {
		// a renderer without masks: whole pixels stepped in to follow the corners
		pixman_region32_t shape;

		pixman_region32_init_rect(&shape, x, y + (int32_t)corner, w, h - 2 * corner);
		for (uint32_t i = 0; i < corner; i++) {
			float dy = corner - i - 0.5f;
			int32_t in = (int32_t)corner - (int32_t)lroundf(sqrtf((float)corner * corner - dy * dy));

			pixman_region32_union_rect(&shape, &shape, x + in, y + (int32_t)i, w - 2 * (uint32_t)in, 1);
			pixman_region32_union_rect(&shape, &shape, x + in, y + (int32_t)(h - 1 - i), w - 2 * (uint32_t)in, 1);
		}
		pixman_region32_intersect(&shape, &shape, region);
		if (pixman_region32_not_empty(&shape))
			renderer->impl->blur_region(renderer, &shape, radius);
		pixman_region32_fini(&shape);
	} else {
		mask = cached_mask(cache, w, h, corner, 0, 255, false, 0, &generation);
		if (mask)
			blur_in_memory(renderer, region, radius, mask, x, y);
	}
}
