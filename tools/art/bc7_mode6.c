// bc7_mode6.c: encodes an opaque RGBA8 picture (a raw file, W x H x 4 bytes) to BC7, using mode 6 only (one subset, 7-bit RGBA end points
// with a p-bit each, 16 four-bit indices). Good for smooth gradients and soft lines, which is what the PS5SX3 home-screen background is.
//
//   bc7_mode6 in.rgba W H out.bc7        (W and H multiples of 4; the output is the blocks, row by row, 16 bytes each, no header)
//
// End points use p-bit 1 on both ends, so alpha 255 is exact and the colour end points are odd 8-bit values (error of at most 1).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const int WT[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

static void put_bits(uint8_t* b, int* pos, uint32_t v, int n)
{
	for (int i = 0; i < n; i++)
	{
		b[*pos >> 3] |= (uint8_t)(((v >> i) & 1) << (*pos & 7));
		(*pos)++;
	}
}

static int clampi(int v, int lo, int hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

// the 16 palette colours of two 8-bit end points, as the decoder makes them
static void palette(const int e0[3], const int e1[3], int pal[16][3])
{
	for (int k = 0; k < 16; k++)
		for (int c = 0; c < 3; c++)
			pal[k][c] = ((64 - WT[k]) * e0[c] + WT[k] * e1[c] + 32) >> 6;
}

static double block_error(const float c[16][3], const int e0[3], const int e1[3], int idx[16])
{
	int pal[16][3];
	palette(e0, e1, pal);
	double err = 0;
	for (int i = 0; i < 16; i++)
	{
		double best = 1e30;
		int bi = 0;
		for (int k = 0; k < 16; k++)
		{
			double dr = c[i][0] - pal[k][0], dg = c[i][1] - pal[k][1], db = c[i][2] - pal[k][2];
			double d = dr * dr + dg * dg + db * db;
			if (d < best)
			{
				best = d;
				bi = k;
			}
		}
		idx[i] = bi;
		err += best;
	}
	return err;
}

// 7-bit value of a float end point whose 8-bit value is (v7 << 1) | 1
static int q7(float e)
{
	return clampi((int)floorf((e - 1.0f) * 0.5f + 0.5f), 0, 127);
}

static void encode_block(const uint8_t px[16][4], uint8_t out[16])
{
	float c[16][3];
	float mean[3] = {0, 0, 0};
	for (int i = 0; i < 16; i++)
		for (int k = 0; k < 3; k++)
		{
			c[i][k] = px[i][k];
			mean[k] += c[i][k] / 16.0f;
		}

	// the principal axis of the 16 colours (power iteration on the covariance)
	float cov[3][3] = {{0}};
	for (int i = 0; i < 16; i++)
		for (int a = 0; a < 3; a++)
			for (int b = 0; b < 3; b++)
				cov[a][b] += (c[i][a] - mean[a]) * (c[i][b] - mean[b]);
	float ax[3] = {0.57735f, 0.57735f, 0.57735f};
	for (int it = 0; it < 8; it++)
	{
		float n[3];
		for (int a = 0; a < 3; a++)
			n[a] = cov[a][0] * ax[0] + cov[a][1] * ax[1] + cov[a][2] * ax[2];
		float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
		if (len < 1e-6f)
			break;
		for (int a = 0; a < 3; a++)
			ax[a] = n[a] / len;
	}
	float tmin = 1e30f, tmax = -1e30f;
	for (int i = 0; i < 16; i++)
	{
		float t = (c[i][0] - mean[0]) * ax[0] + (c[i][1] - mean[1]) * ax[1] + (c[i][2] - mean[2]) * ax[2];
		if (t < tmin) tmin = t;
		if (t > tmax) tmax = t;
	}
	float E0[3], E1[3];
	for (int k = 0; k < 3; k++)
	{
		E0[k] = mean[k] + tmin * ax[k];
		E1[k] = mean[k] + tmax * ax[k];
	}

	int best_e0[3] = {0, 0, 0}, best_e1[3] = {0, 0, 0}, best_idx[16] = {0};
	double best_err = 1e30;
	for (int round = 0; round < 4; round++)
	{
		int e0[3], e1[3], idx[16];
		for (int k = 0; k < 3; k++)
		{
			e0[k] = q7(E0[k]) * 2 + 1;
			e1[k] = q7(E1[k]) * 2 + 1;
		}
		double err = block_error(c, e0, e1, idx);
		if (err < best_err)
		{
			best_err = err;
			memcpy(best_e0, e0, sizeof e0);
			memcpy(best_e1, e1, sizeof e1);
			memcpy(best_idx, idx, sizeof idx);
		}
		// least-squares end points for these indices
		double saa = 0, sab = 0, sbb = 0;
		double sac[3] = {0, 0, 0}, sbc[3] = {0, 0, 0};
		for (int i = 0; i < 16; i++)
		{
			double a = WT[idx[i]] / 64.0, b = 1.0 - a;
			saa += a * a;
			sab += a * b;
			sbb += b * b;
			for (int k = 0; k < 3; k++)
			{
				sac[k] += a * c[i][k];
				sbc[k] += b * c[i][k];
			}
		}
		double det = sbb * saa - sab * sab;
		if (det < 1e-6)
			break;
		for (int k = 0; k < 3; k++)
		{
			E0[k] = (float)((sbc[k] * saa - sac[k] * sab) / det);
			E1[k] = (float)((sac[k] * sbb - sbc[k] * sab) / det);
			E0[k] = E0[k] < 0 ? 0 : (E0[k] > 255 ? 255 : E0[k]);
			E1[k] = E1[k] < 0 ? 0 : (E1[k] > 255 ? 255 : E1[k]);
		}
	}

	// the anchor: pixel 0's index must have its top bit clear; if not, swap the end points and invert the indices
	if (best_idx[0] >= 8)
	{
		for (int k = 0; k < 3; k++)
		{
			int t = best_e0[k];
			best_e0[k] = best_e1[k];
			best_e1[k] = t;
		}
		for (int i = 0; i < 16; i++)
			best_idx[i] = 15 - best_idx[i];
	}

	memset(out, 0, 16);
	int pos = 0;
	put_bits(out, &pos, 64, 7);                                // mode 6: six zero bits, then a one
	for (int k = 0; k < 3; k++)
	{
		put_bits(out, &pos, (uint32_t)(best_e0[k] >> 1), 7);
		put_bits(out, &pos, (uint32_t)(best_e1[k] >> 1), 7);
	}
	put_bits(out, &pos, 127, 7);                               // alpha end points: 127 with p-bit 1 = 255
	put_bits(out, &pos, 127, 7);
	put_bits(out, &pos, 1, 1);                                 // p-bits
	put_bits(out, &pos, 1, 1);
	put_bits(out, &pos, (uint32_t)best_idx[0], 3);
	for (int i = 1; i < 16; i++)
		put_bits(out, &pos, (uint32_t)best_idx[i], 4);
	if (pos != 128)
	{
		fprintf(stderr, "bit count %d\n", pos);
		exit(3);
	}
}

int main(int argc, char** argv)
{
	if (argc != 5)
	{
		fprintf(stderr, "usage: bc7_mode6 in.rgba W H out.bc7\n");
		return 2;
	}
	int W = atoi(argv[2]), H = atoi(argv[3]);
	if (W <= 0 || H <= 0 || (W & 3) || (H & 3))
		return 2;
	size_t bytes = (size_t)W * H * 4;
	uint8_t* img = (uint8_t*)malloc(bytes);
	FILE* f = fopen(argv[1], "rb");
	if (!f || fread(img, 1, bytes, f) != bytes)
	{
		fprintf(stderr, "cannot read %s\n", argv[1]);
		return 1;
	}
	fclose(f);
	size_t nblocks = (size_t)(W / 4) * (H / 4);
	uint8_t* outb = (uint8_t*)malloc(nblocks * 16);
	size_t n = 0;
	for (int by = 0; by < H; by += 4)
		for (int bx = 0; bx < W; bx += 4)
		{
			uint8_t px[16][4];
			for (int y = 0; y < 4; y++)
				for (int x = 0; x < 4; x++)
					memcpy(px[y * 4 + x], img + ((size_t)(by + y) * W + bx + x) * 4, 4);
			encode_block(px, outb + n * 16);
			n++;
		}
	f = fopen(argv[4], "wb");
	if (!f || fwrite(outb, 16, nblocks, f) != nblocks)
		return 1;
	fclose(f);
	printf("encoded %zu blocks\n", nblocks);
	return 0;
}
