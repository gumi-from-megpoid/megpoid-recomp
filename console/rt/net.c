/* Playing together needs the PSP's own wireless, for which there is nothing here: the switch is off. */
#include <psprecomp/hle.h>

int psp_netadhoc_netconf(uint32_t action, uint32_t param) { (void)action; (void)param; return -1; }
const char *psp_netadhoc_nickname(void) { return "GUMI"; }

static void off(void) { psp_ret(0); }
static void fail(void) { psp_ret(0x80410B00u); }
void net_register(void) {
    static const uint32_t FAIL[] = { 0xE1D621D7, 0xE26F226E, 0x08FFF7A0, 0x81AEE1BE, 0xDED9D28E, 0x6F92741B, 0x7F27BB5E, 0xABED3790, 0xC7C1FC57, 0xDFE53E03, 0x5E7F79C9, 0xEC0635C1 };
    for (size_t i = 0; i < sizeof FAIL / sizeof *FAIL; i++) psp_hle_register(FAIL[i], NULL, NULL, fail);
    psp_hle_register(0xD7763699, NULL, NULL, off);     /* sceWlanGetSwitchState */
}
