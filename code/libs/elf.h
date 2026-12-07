#ifndef __LIBS_ELF_H__
#define __LIBS_ELF_H__

#include <defs.h>

#define ELF_MAGIC   0x464C457FU         // "\x7FELF" in little endian
#define ELF_CLASS64 2
#define ELF_DATA_LSB 1
#define ELF_VERSION_CURRENT 1
#define ELF_ET_EXEC 2
#define ELF_EM_RISCV 243

/* ELF64 文件头。本实验用它验证二进制类型、定位程序头表并读取启动入口。 */
struct elfhdr {
    uint32_t e_magic;     // ELF 魔数
    uint8_t e_elf[12];    // 标识字节，包含位宽、字节序、版本和 ABI 信息
    uint16_t e_type;      // 文件类型，本实验接收 ET_EXEC
    uint16_t e_machine;   // 指令集标识，本实验接收 RISC-V
    uint32_t e_version;   // ELF 文件格式版本
    uint64_t e_entry;     // 可执行文件的用户态入口虚拟地址
    uint64_t e_phoff;     // 程序头表的文件偏移
    uint64_t e_shoff;     // 节头表的文件偏移
    uint32_t e_flags;     // 体系结构相关的标志
    uint16_t e_ehsize;    // ELF 文件头的大小
    uint16_t e_phentsize; // 每个程序头表项的大小
    uint16_t e_phnum;     // 程序头表项数
    uint16_t e_shentsize; // 每个节头表项的大小
    uint16_t e_shnum;     // 节头表项数
    uint16_t e_shstrndx;  // 节名字符串表的节索引
};

/* 程序头表项，描述一个段的运行时布局。load_icode 按 PT_LOAD 装载段。 */
struct proghdr {
    uint32_t p_type;   // 段类型，PT_LOAD 表示需要建立映射
    uint32_t p_flags;  // 段声明的读、写、执行权限
    uint64_t p_offset; // 段内容在 ELF 中的字节偏移
    uint64_t p_va;     // 段在用户地址空间的起点
    uint64_t p_pa;     // ELF 记录的物理地址，本实验由内核自行分配物理页
    uint64_t p_filesz; // ELF 中包含的实际字节数
    uint64_t p_memsz;  // 内存中占用的字节数，超出 p_filesz 的部分清零
    uint64_t p_align;  // ELF 声明的段对齐约束
};

/* values for Proghdr::p_type */
#define ELF_PT_LOAD                     1

/* flag bits for Proghdr::p_flags */
#define ELF_PF_X                        1
#define ELF_PF_W                        2
#define ELF_PF_R                        4

#endif /* !__LIBS_ELF_H__ */

