# Lab 6 截图目录

以下 6 张分工 A 实测截图已基于 `../evidence/A-lab6/` 中的真实编译、QEMU、GDB 与 `make grade` 日志生成：

- `A-01-compile-a-files.png`：分工 A 5 个核心文件 `-Wall -Werror` 零告警编译、`git diff --stat` 与 `tools/inject.py` 锚点校验
- `A-02-round1-rr-priority-matrix.png`：第一轮联调（RR）`priority`、`matrix` 与 7 项回归实测输出
- `A-03-gdb-clock-to-tick.png`：GDB 前半段（`sched_init` → `SYS_lab6_set_priority` → `IRQ_S_TIMER` → `sched_class_proc_tick`）
- `A-04-gdb-schedule-to-switch.png`：GDB 后半段（`schedule` → `proc_run` → `switch_to` → `SYS_gettime`）
- `A-05-round2-stride-priority.png`：第二轮联调（Stride）`priority` 与 GDB 斜堆/切换核验
- `A-06-make-grade-60.png`：官方 `make grade` 60/60 满分输出

待分工 B、C 合入 `lab6` 分支后，如需在正式 `code/` 目录下复拍整组现场截图，可按 `../资料/A-截图操作指南.md` 逐步执行并同名替换。
