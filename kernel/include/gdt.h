#ifndef NYX_GDT_H
#define NYX_GDT_H

#include <stdint.h>

/* Segment selectors (order matches SYSRETQ expectations: UD=0x18, UC=0x20) */
#define GDT_NULL_SEL        0x00
#define GDT_KERNEL_CODE_SEL 0x08
#define GDT_KERNEL_DATA_SEL 0x10
#define GDT_USER_DATA_SEL   0x18 /* Ring 3 selector: 0x18 | 3 = 0x1B */
#define GDT_USER_CODE_SEL   0x20 /* Ring 3 selector: 0x20 | 3 = 0x23 */
#define GDT_TSS_SEL         0x28 /* 64-bit TSS spans slots 5 and 6 (16 bytes) */

void gdt_init(void);
void gdt_init_tss(uint64_t initial_rsp0);
void gdt_set_tss_rsp0(uint64_t rsp0);

#endif /* NYX_GDT_H */
