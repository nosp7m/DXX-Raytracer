#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Loads the high-resolution basecolor (albedo) replacement for a Descent bitmap
   from user-provided SGV asset vaults (e.g. DMRP). Returns 1 on success and
   hands back a malloc'd RGBA8 buffer that the caller must free(). Returns 0 if
   no vault or replacement texture exists for this bitmap, in which case the
   caller uses the original game texture.

   LICENSING WARNING: DMRP is an optional, user-provided fan mod whose license
   prohibits any form of distribution. Never commit, bundle, or redistribute
   DMRP vaults/SGV files/textures/materials with this project, its builds, or
   its shipments; users install DMRP separately and locally. */
int dmrp_load_basecolor(const char *bitmap_name, unsigned char **out_rgba, int *out_w, int *out_h);

/* Name of the last asset file successfully loaded from the vaults / disk. */
const char *dmrp_last_loaded_name(void);

#ifdef __cplusplus
}
#endif
