#include "gdt.h"

struct gdt_entry {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t  base_mid;
    uint8_t  access;
    uint8_t  granularity;
    uint8_t  base_high;
} __attribute__((packed));

struct gdt_tss_entry {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t  base_mid;
    uint8_t  access;
    uint8_t  granularity;
    uint8_t  base_high;
    uint32_t base_upper;
    uint32_t reserved;
} __attribute__((packed));

struct tss64 {
    uint32_t reserved0;
    uint64_t rsp0;
    uint64_t rsp1;
    uint64_t rsp2;
    uint64_t reserved1;
    uint64_t ist1;
    uint64_t ist2;
    uint64_t ist3;
    uint64_t ist4;
    uint64_t ist5;
    uint64_t ist6;
    uint64_t ist7;
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t iomap_base;
} __attribute__((packed));

struct gdt_table {
    struct gdt_entry     null;
    struct gdt_entry     kcode;
    struct gdt_entry     kdata;
    struct gdt_entry     udata;
    struct gdt_entry     ucode;
    struct gdt_tss_entry tss;
} __attribute__((packed));

struct gdt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

static struct gdt_table g_gdt;
static struct tss64     g_tss;
static struct gdt_ptr   g_gdt_ptr;

static void set_entry(struct gdt_entry *e, uint8_t access, uint8_t gran) {
    e->limit_low   = 0;
    e->base_low    = 0;
    e->base_mid    = 0;
    e->access      = access;
    e->granularity = gran;
    e->base_high   = 0;
}

static void set_tss_descriptor(struct gdt_tss_entry *e, uint64_t base, uint32_t limit) {
    e->limit_low   = (uint16_t)(limit & 0xFFFF);
    e->base_low    = (uint16_t)(base & 0xFFFF);
    e->base_mid    = (uint8_t)((base >> 16) & 0xFF);
    e->access      = 0x89; /* Present, DPL 0, Available 64-bit TSS */
    e->granularity = (uint8_t)((limit >> 16) & 0x0F);
    e->base_high   = (uint8_t)((base >> 24) & 0xFF);
    e->base_upper  = (uint32_t)((base >> 32) & 0xFFFFFFFF);
    e->reserved    = 0;
}

void gdt_init(void) {
    set_entry(&g_gdt.null,  0x00, 0x00);
    set_entry(&g_gdt.kcode, 0x9A, 0x20); /* 64-bit kernel code (L=1, D=0) */
    set_entry(&g_gdt.kdata, 0x92, 0x00); /* 64-bit kernel data */
    set_entry(&g_gdt.udata, 0xF2, 0x00); /* 64-bit user data (DPL=3) */
    set_entry(&g_gdt.ucode, 0xFA, 0x20); /* 64-bit user code (DPL=3, L=1, D=0) */

    uint64_t tss_base = (uint64_t)&g_tss;
    set_tss_descriptor(&g_gdt.tss, tss_base, (uint32_t)(sizeof(g_tss) - 1));

    g_gdt_ptr.limit = (uint16_t)(sizeof(g_gdt) - 1);
    g_gdt_ptr.base  = (uint64_t)&g_gdt;

    __asm__ volatile (
        "lgdt %[gdtr]\n\t"
        "pushq %[kcode]\n\t"
        "leaq 1f(%%rip), %%rax\n\t"
        "pushq %%rax\n\t"
        "lretq\n\t"
        "1:\n\t"
        "movw %[kdata], %%ax\n\t"
        "movw %%ax, %%ds\n\t"
        "movw %%ax, %%es\n\t"
        "movw %%ax, %%fs\n\t"
        "movw %%ax, %%gs\n\t"
        "movw %%ax, %%ss\n\t"
        :
        : [gdtr]  "m"(g_gdt_ptr),
          [kcode] "i"(GDT_KERNEL_CODE_SEL),
          [kdata] "i"(GDT_KERNEL_DATA_SEL)
        : "rax", "memory"
    );
}

void gdt_init_tss(uint64_t initial_rsp0) {
    uint8_t *p = (uint8_t *)&g_tss;
    for (uint32_t i = 0; i < sizeof(g_tss); i++) {
        p[i] = 0;
    }

    g_tss.rsp0       = initial_rsp0;
    g_tss.iomap_base = (uint16_t)sizeof(g_tss);

    /* Ensure TSS descriptor is marked Available (0x89) before reloading TR */
    set_tss_descriptor(&g_gdt.tss, (uint64_t)&g_tss, (uint32_t)(sizeof(g_tss) - 1));

    __asm__ volatile ("ltr %0" : : "r"((uint16_t)GDT_TSS_SEL));
}

void gdt_set_tss_rsp0(uint64_t rsp0) {
    g_tss.rsp0 = rsp0;
}
