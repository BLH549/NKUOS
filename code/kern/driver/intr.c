#include <intr.h>
#include <riscv.h>

/* 设置 SIE，允许本 hart 响应 S 态中断。 */
void intr_enable(void) { set_csr(sstatus, SSTATUS_SIE); }

/* 清除 SIE，保护本 hart 上需要连续完成的内核操作。 */
void intr_disable(void) { clear_csr(sstatus, SSTATUS_SIE); }
