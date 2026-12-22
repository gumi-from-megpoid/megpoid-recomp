#ifndef MEGPOID_FIRMWARE_H
#define MEGPOID_FIRMWARE_H

/* The firmware functions Megpoid calls that psprecomp does not have. After psp_hle_init(). */
void firmware_register(void);
void atrac_register(void);

#endif
