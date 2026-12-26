/* Minimal SGV vault / DMRP basecolor loader for the classic OpenGL renderer.
   Reads assets/textures/<bitmap>.material and the referenced basecolor
   texture (.dds / .png) straight from the vaults listed in the "vaults" file.
   Only the albedo/basecolor texture is used; the fixed-function OpenGL
   renderer has no PBR pipeline for normal/metallic/roughness/emissive maps.

   LICENSING WARNING: DMRP is an optional, user-provided third-party mod whose
   license prohibits any form of distribution. Do NOT commit, bundle, or
   redistribute DMRP files (`vaults`, `*.sgv`, extracted textures/materials,
   or archives) with this project, its builds, or its shipments. This loader
   only reads files a user supplies locally; without them the game falls back
   to the original Descent textures. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <ctype.h>

#include <bcdec.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include "../../../RT/Renderer/Backend/DX12/STB/stb_image.h"

#include "dmrp.h"

#define DMRP_MAX_VAULTS 16

static char g_vault_paths[DMRP_MAX_VAULTS][512];
static int g_vault_count = -1;
static char g_last_loaded[256];

static uint32_t rd32(const unsigned char *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void dmrp_init_vaults(void)
{
	if (g_vault_count >= 0)
		return;

	g_vault_count = 0;

	FILE *f = fopen("vaults", "rb");
	if (!f)
		return;

	char line[1024];
	while (fgets(line, sizeof(line), f))
	{
		char *p = line;
		while (*p == ' ' || *p == '\t')
			p++;

		char *end = p + strlen(p);
		while (end > p && (end[-1] == '\r' || end[-1] == '\n' || end[-1] == ' ' || end[-1] == '\t'))
			*--end = 0;

		if (!*p || *p == '#')
			continue;

		FILE *vf = fopen(p, "rb");
		if (!vf)
			continue;
		fclose(vf);

		if (g_vault_count < DMRP_MAX_VAULTS)
		{
			strncpy(g_vault_paths[g_vault_count], p, sizeof(g_vault_paths[0]) - 1);
			g_vault_paths[g_vault_count][sizeof(g_vault_paths[0]) - 1] = 0;
			g_vault_count++;
		}
	}

	fclose(f);
}

static int vault_get_file(const char *name, unsigned char **out_data, size_t *out_len)
{
	dmrp_init_vaults();

	for (int v = 0; v < g_vault_count; v++)
	{
		FILE *f = fopen(g_vault_paths[v], "rb");
		if (!f)
			continue;

		unsigned char hdr[19];
		if (fread(hdr, 1, sizeof(hdr), f) != sizeof(hdr) ||
			memcmp(hdr, "SGV!", 4) != 0 || hdr[4] != 1 || hdr[5] != 0)
		{
			fclose(f);
			continue;
		}

		uint32_t entries = rd32(hdr + 6);
		uint32_t index_size = rd32(hdr + 10);
		unsigned char hash_fn = hdr[14];
		uint32_t modifier = rd32(hdr + 15);

		if (entries == 0 || index_size == 0)
		{
			fclose(f);
			continue;
		}

		uint32_t hash = 0;
		if (hash_fn == 1)
		{
			for (const unsigned char *c = (const unsigned char *)name; *c; c++)
				hash = (uint32_t)(hash * modifier + *c) % index_size;
		}

		for (uint32_t probe = 0; probe < index_size; probe++)
		{
			if (_fseeki64(f, (long long)(19 + (uint64_t)hash * 264), SEEK_SET) != 0)
				break;

			unsigned char e[264];
			if (fread(e, 1, sizeof(e), f) != sizeof(e))
				break;

			if (e[0] == 0)
				break;

			char key[257];
			memcpy(key, e, 256);
			key[256] = 0;

			if (strcmp(key, name) == 0)
			{
				uint32_t loc = rd32(e + 256);
				uint32_t len = rd32(e + 260);

				unsigned char *buf = (unsigned char *)malloc((size_t)len + 1);
				if (!buf)
				{
					fclose(f);
					return 0;
				}

				if (_fseeki64(f, (long long)loc, SEEK_SET) != 0 ||
					fread(buf, 1, len, f) != len)
				{
					free(buf);
					fclose(f);
					return 0;
				}

				buf[len] = 0;
				fclose(f);

				*out_data = buf;
				*out_len = len;
				return 1;
			}

			hash = (hash + 1) % index_size;
		}

		fclose(f);
	}

	return 0;
}

static int disk_get_file(const char *name, unsigned char **out_data, size_t *out_len)
{
	FILE *f = fopen(name, "rb");
	if (!f)
		return 0;

	fseek(f, 0, SEEK_END);
	long long len = _ftelli64(f);
	if (len < 0 || len > 0x40000000LL)
	{
		fclose(f);
		return 0;
	}
	fseek(f, 0, SEEK_SET);

	unsigned char *buf = (unsigned char *)malloc((size_t)len + 1);
	if (!buf)
	{
		fclose(f);
		return 0;
	}

	if (len > 0 && fread(buf, 1, (size_t)len, f) != (size_t)len)
	{
		free(buf);
		fclose(f);
		return 0;
	}

	buf[len] = 0;
	fclose(f);

	*out_data = buf;
	*out_len = (size_t)len;
	return 1;
}

static int load_asset(const char *path, unsigned char **out_data, size_t *out_len)
{
	if (vault_get_file(path, out_data, out_len))
		return 1;
	return disk_get_file(path, out_data, out_len);
}

typedef struct DmrpMaterialOverrides
{
	char albedo[128];
	char emissive[128];
	float emissive_strength;
	float emissive_color[3];
} DmrpMaterialOverrides;

static void parse_material_override(const char *text, size_t len, DmrpMaterialOverrides *out)
{
	const char *p = text;
	const char *end = text + len;

	while (p < end)
	{
		const char *line_end = p;
		while (line_end < end && *line_end != '\n' && *line_end != '\r')
			line_end++;

		const char *a = p;
		while (a < line_end && (*a == ' ' || *a == '\t'))
			a++;

		if (a < line_end && *a != '#')
		{
			const char *eq = a;
			while (eq < line_end && *eq != '=')
				eq++;

			if (eq < line_end)
			{
				const char *ke = eq;
				while (ke > a && (ke[-1] == ' ' || ke[-1] == '\t'))
					ke--;

				const char *vs = eq + 1;
				while (vs < line_end && (*vs == ' ' || *vs == '\t'))
					vs++;

				const char *ve = vs;
				while (ve < line_end && *ve != '#')
					ve++;
				while (ve > vs && (ve[-1] == ' ' || ve[-1] == '\t' || ve[-1] == '\r'))
					ve--;

				size_t klen = (size_t)(ke - a);
				if (ve - vs >= 2 && vs[0] == '"' && ve[-1] == '"')
				{
					vs++;
					ve--;
				}

				size_t vlen = (size_t)(ve - vs);
				char value[256];
				if (vlen >= sizeof(value))
					vlen = sizeof(value) - 1;
				memcpy(value, vs, vlen);
				value[vlen] = 0;

				if (klen == 14 && strncmp(a, "albedo_texture", 14) == 0)
				{
					if (vlen > 0 && vlen < sizeof(out->albedo))
						strcpy(out->albedo, value);
				}
				else if (klen == 16 && strncmp(a, "emissive_texture", 16) == 0)
				{
					if (vlen > 0 && vlen < sizeof(out->emissive))
						strcpy(out->emissive, value);
				}
				else if (klen == 17 && strncmp(a, "emissive_strength", 17) == 0)
				{
					out->emissive_strength = (float)atof(value);
				}
				else if (klen == 14 && strncmp(a, "emissive_color", 14) == 0)
				{
					char *endp = NULL;
					float r = strtof(value, &endp);
					if (endp && *endp == ',')
					{
						float g = strtof(endp + 1, &endp);
						if (endp && *endp == ',')
						{
							float b = strtof(endp + 1, &endp);
							out->emissive_color[0] = r;
							out->emissive_color[1] = g;
							out->emissive_color[2] = b;
						}
					}
				}
			}
		}

		p = line_end;
		while (p < end && (*p == '\n' || *p == '\r'))
			p++;
	}
}

static int ends_with_ci(const char *s, const char *suffix)
{
	size_t slen = strlen(s), xlen = strlen(suffix);
	if (slen < xlen)
		return 0;
	for (size_t i = 0; i < xlen; i++)
	{
		if (tolower((unsigned char)s[slen - xlen + i]) != tolower((unsigned char)suffix[i]))
			return 0;
	}
	return 1;
}

/* BCn DDS (the DMRP basecolor maps are BC7_UNORM). Only the top mip is decoded;
   OpenGL generates the remaining mip levels on upload. */
static int decode_dds(const unsigned char *data, size_t len, unsigned char **out, int *out_w, int *out_h)
{
	if (len < 128 || memcmp(data, "DDS ", 4) != 0 || rd32(data + 4) != 124)
		return 0;

	uint32_t height = rd32(data + 12);
	uint32_t width = rd32(data + 16);
	uint32_t fourcc = rd32(data + 84);

	if (width == 0 || height == 0 || (width & 3) || (height & 3) || width > 16384 || height > 16384)
		return 0;

	enum { FMT_BC1, FMT_BC2, FMT_BC3, FMT_BC7, FMT_UNSUPPORTED } fmt = FMT_UNSUPPORTED;
	size_t data_offset = 128;
	uint32_t block_size = 0;

	if (fourcc == 0x30315844u) /* "DX10" */
	{
		if (len < 148)
			return 0;
		uint32_t dxgi = rd32(data + 128);
		data_offset = 148;
		switch (dxgi)
		{
			case 71: case 72: fmt = FMT_BC1; block_size = 8;  break; /* BC1_UNORM(_SRGB) */
			case 74: case 75: fmt = FMT_BC2; block_size = 16; break; /* BC2_UNORM(_SRGB) */
			case 77: case 78: fmt = FMT_BC3; block_size = 16; break; /* BC3_UNORM(_SRGB) */
			case 98: case 99: fmt = FMT_BC7; block_size = 16; break; /* BC7_UNORM(_SRGB) */
			default: return 0;
		}
	}
	else if (fourcc == 0x31545844u) /* "DXT1" */
	{
		fmt = FMT_BC1;
		block_size = 8;
	}
	else if (fourcc == 0x33545844u) /* "DXT3" */
	{
		fmt = FMT_BC2;
		block_size = 16;
	}
	else if (fourcc == 0x35545844u) /* "DXT5" */
	{
		fmt = FMT_BC3;
		block_size = 16;
	}
	else
	{
		return 0;
	}

	uint64_t blocks_x = width / 4;
	uint64_t blocks_y = height / 4;
	uint64_t needed = blocks_x * blocks_y * block_size;
	if (len < data_offset + needed)
		return 0;

	unsigned char *pixels = (unsigned char *)malloc((size_t)width * (size_t)height * 4);
	if (!pixels)
		return 0;

	const unsigned char *src = data + data_offset;
	unsigned char block[64];

	for (uint64_t by = 0; by < blocks_y; by++)
	{
		for (uint64_t bx = 0; bx < blocks_x; bx++)
		{
			if (fmt == FMT_BC7)
				bcdec_bc7(src, block, 16);
			else if (fmt == FMT_BC1)
				bcdec_bc1(src, block, 16);
			else if (fmt == FMT_BC2)
				bcdec_bc2(src, block, 16);
			else
				bcdec_bc3(src, block, 16);

			src += block_size;

			for (int r = 0; r < 4; r++)
			{
				unsigned char *dst = pixels + (((size_t)(by * 4 + r) * width) + (size_t)bx * 4) * 4;
				memcpy(dst, block + r * 16, 16);
			}
		}
	}

	*out = pixels;
	*out_w = (int)width;
	*out_h = (int)height;
	return 1;
}

static int decode_png(const unsigned char *data, size_t len, unsigned char **out, int *out_w, int *out_h)
{
	int w = 0, h = 0, channels = 0;
	unsigned char *pixels = stbi_load_from_memory(data, (int)len, &w, &h, &channels, 4);
	if (!pixels || w <= 0 || h <= 0)
	{
		if (pixels)
			stbi_image_free(pixels);
		return 0;
	}

	*out = pixels;
	*out_w = w;
	*out_h = h;
	return 1;
}

static int try_texture_asset(const char *path, unsigned char **out_rgba, int *out_w, int *out_h)
{
	unsigned char *raw = NULL;
	size_t len = 0;
	if (!load_asset(path, &raw, &len) || len == 0)
	{
		if (raw)
			free(raw);
		return 0;
	}

	int ok = 0;
	if (len >= 4 && memcmp(raw, "DDS ", 4) == 0)
		ok = decode_dds(raw, len, out_rgba, out_w, out_h);
	else if (len >= 8 && raw[0] == 0x89 && raw[1] == 'P' && raw[2] == 'N' && raw[3] == 'G')
		ok = decode_png(raw, len, out_rgba, out_w, out_h);

	free(raw);

	if (ok)
	{
		strncpy(g_last_loaded, path, sizeof(g_last_loaded) - 1);
		g_last_loaded[sizeof(g_last_loaded) - 1] = 0;
	}

	return ok;
}

int dmrp_load_basecolor(const char *bitmap_name, unsigned char **out_rgba, int *out_w, int *out_h)
{
	if (!bitmap_name || !*bitmap_name)
		return 0;

	*out_rgba = NULL;
	*out_w = 0;
	*out_h = 0;
	g_last_loaded[0] = 0;

	/* Convert the bitmap name to the DMRP naming scheme: e.g. door04#0 -> door04_0 */
	char name[64];
	size_t n = 0;
	for (const char *c = bitmap_name; *c && n < sizeof(name) - 1; c++)
	{
		char ch = *c;
		if (ch == '#')
			ch = '_';
		name[n++] = (char)tolower((unsigned char)ch);
	}
	name[n] = 0;

	/* Defaults match RTmaterials.c; assets/textures/<name>.material may override them. */
	DmrpMaterialOverrides material;
	memset(&material, 0, sizeof(material));
	snprintf(material.albedo, sizeof(material.albedo), "%s_basecolor", name);
	snprintf(material.emissive, sizeof(material.emissive), "%s_emissive", name);
	material.emissive_strength = 1.0f;
	material.emissive_color[0] = 1.0f;
	material.emissive_color[1] = 1.0f;
	material.emissive_color[2] = 1.0f;

	char material_path[256];
	snprintf(material_path, sizeof(material_path), "assets/textures/%s.material", name);

	unsigned char *material_data = NULL;
	size_t material_len = 0;
	if (load_asset(material_path, &material_data, &material_len))
	{
		if (material_data && material_len > 0)
			parse_material_override((const char *)material_data, material_len, &material);
		free(material_data);
	}

	/* Build the candidate texture paths in the same order as the raytracer:
	   .dds first, then .png. If the material already names an extension, respect it. */
	char candidates[2][256];
	int candidate_count = 0;

	if (ends_with_ci(material.albedo, ".dds") || ends_with_ci(material.albedo, ".png"))
	{
		snprintf(candidates[candidate_count++], sizeof(candidates[0]), "assets/textures/%s", material.albedo);
	}
	else
	{
		snprintf(candidates[candidate_count++], sizeof(candidates[0]), "assets/textures/%s.dds", material.albedo);
		snprintf(candidates[candidate_count++], sizeof(candidates[0]), "assets/textures/%s.png", material.albedo);
	}

	int base_loaded = 0;
	for (int i = 0; i < candidate_count; i++)
	{
		if (try_texture_asset(candidates[i], out_rgba, out_w, out_h))
		{
			base_loaded = 1;
			break;
		}
	}

	if (!base_loaded)
		return 0;

	char base_loaded_name[256];
	strncpy(base_loaded_name, g_last_loaded, sizeof(base_loaded_name) - 1);
	base_loaded_name[sizeof(base_loaded_name) - 1] = 0;

	/* The fixed-function OpenGL renderer has no PBR emissive pass, so fold the
	   emission map (and material strength/color) into the basecolor texture.
	   This is what keeps ceiling lights, enemy eyes, etc. from rendering black. */
	if (material.emissive_strength > 0.0f && material.emissive[0])
	{
		candidate_count = 0;
		if (ends_with_ci(material.emissive, ".dds") || ends_with_ci(material.emissive, ".png"))
		{
			snprintf(candidates[candidate_count++], sizeof(candidates[0]), "assets/textures/%s", material.emissive);
		}
		else
		{
			snprintf(candidates[candidate_count++], sizeof(candidates[0]), "assets/textures/%s.dds", material.emissive);
			snprintf(candidates[candidate_count++], sizeof(candidates[0]), "assets/textures/%s.png", material.emissive);
		}

		unsigned char *emissive_pixels = NULL;
		int em_w = 0, em_h = 0;
		int emissive_loaded = 0;
		for (int i = 0; i < candidate_count; i++)
		{
			if (try_texture_asset(candidates[i], &emissive_pixels, &em_w, &em_h))
			{
				emissive_loaded = 1;
				break;
			}
		}

		if (emissive_loaded)
		{
			unsigned char *base = *out_rgba;
			int base_w = *out_w;
			int base_h = *out_h;

			for (int y = 0; y < base_h; y++)
			{
				int ey = (int)(((long long)y * em_h) / base_h);
				for (int x = 0; x < base_w; x++)
				{
					int ex = (int)(((long long)x * em_w) / base_w);
					const unsigned char *em = emissive_pixels + ((size_t)ey * em_w + ex) * 4;
					unsigned char *dst = base + ((size_t)y * base_w + x) * 4;

					float em_alpha = em[3] / 255.0f;
					for (int c = 0; c < 3; c++)
					{
						float add = em[c] * em_alpha * material.emissive_color[c] * material.emissive_strength;
						float value = dst[c] + add;
						if (value > 255.0f)
							value = 255.0f;
						dst[c] = (unsigned char)value;
					}

					if (em[3] > dst[3])
						dst[3] = em[3];
				}
			}

			free(emissive_pixels);
		}
	}

	strncpy(g_last_loaded, base_loaded_name, sizeof(g_last_loaded) - 1);
	g_last_loaded[sizeof(g_last_loaded) - 1] = 0;

	return 1;
}

const char *dmrp_last_loaded_name(void)
{
	return g_last_loaded;
}
