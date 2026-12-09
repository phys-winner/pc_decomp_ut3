/* Diagnostics are exercised separately in test_rhi_slice; existing fixtures keep their original modes. */
#include <stdint.h>
int rhi_slice_active(void) { return 0; }
void rhi_slice_note(const char *routine, const char *reason, uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{ (void)routine; (void)reason; (void)a; (void)b; (void)c; (void)d; }
void rhi_slice_gpu_draw(void) {}
uint64_t rhi_slice_gpu_draws(void) { return 0; }
void rhi_slice_log(void) {}
