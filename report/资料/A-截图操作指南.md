# Lab 6 分工 A · 逐步截图操作指南

柯云超（2413575）· 适用分支：`lab6` · 截图保存目录：`NKUOS-lab6/report/images/`

本文档与 [report.md](../report.md) 及 [A-调度框架与时钟切换.md](A-调度框架与时钟切换.md) 中的 6 个截图占位符一一对应。把每一步采集的 PNG 按下表文件名放入 `NKUOS-lab6/report/images/` 后，报告中的图片链接即可直接渲染生效（同时可删除对应的 `<!-- [截图占位符 ...] -->` 注释与图注中的 `[待替换截图]` 字样）。

---

## 截图总览与映射表

| 编号 | 保存路径（相对 `NKUOS-lab6/report/`） | 展示内容 | 推荐采集时机 |
| --- | --- | --- | --- |
| A-01 | `images/A-01-compile-a-files.png` | 分工 A 5 个文件 `-Wall -Werror` 零告警编译 + `git diff --stat` | **现在即可在 `NKUOS-lab6` 采集** |
| A-02 | `images/A-02-round1-rr-priority-matrix.png` | 第一轮联调（RR）：`priority`（`1 1 1 1 1`）与 `matrix`（`matrix pass.`） | B/C 合入后在 `NKUOS-lab6/code` 采集（或先在沙箱预拍） |
| A-03 | `images/A-03-gdb-clock-to-tick.png` | GDB 前半段：`sched_init` → `IRQ_S_TIMER` → `sched_class_proc_tick`（`time_slice: 1→0`，`need_resched: 0→1`） | B/C 合入后在 `NKUOS-lab6/code` 采集（或先在沙箱预拍） |
| A-04 | `images/A-04-gdb-schedule-to-switch.png` | GDB 后半段：`schedule()` → `proc_run()` → `switch_to()`（`$satp`/`$sp`/`$ra` 切换）+ `SYS_gettime` | B/C 合入后在 `NKUOS-lab6/code` 采集（或先在沙箱预拍） |
| A-05 | `images/A-05-round2-stride-priority.png` | 第二轮联调（Stride）：切换 `stride_sched_class` 后运行 `priority` | B/C 合入后在 `NKUOS-lab6/code` 采集（或先在沙箱预拍） |
| A-06 | `images/A-06-make-grade-60.png` | 官方 `make grade` 完整通过输出（`Total Score: 60/60`） | B/C 合入后在 `NKUOS-lab6/code` 采集（最终验收必拍） |

---

## 前置准备（每次打开 WSL 终端先执行一次）

打开 Windows Terminal（Ubuntu-22.04 WSL），确认工具链在 `PATH` 中：

```bash
export PATH="/home/kyc/.local/opt/riscv/toolchain-10.2.0/bin:/home/kyc/.local/opt/riscv/qemu-4.1.1/bin:$PATH"
which riscv64-unknown-elf-gcc qemu-system-riscv64 /usr/bin/qemu-system-riscv64 gdb-multiarch
```

> **重要环境提示（防踩坑）**：
> 1. **`make qemu` 与 `make grade`**：必须使用默认 PATH 里的 **QEMU 4.1.1**（`/home/kyc/.local/opt/riscv/qemu-4.1.1/bin/qemu-system-riscv64`），`grade.sh` 原生兼容它；
> 2. **交互式 GDB 调试（步骤 3、4）**：使用系统自带的 **QEMU 6.2.0**（`/usr/bin/qemu-system-riscv64`）配合 **`gdb-multiarch`**（12.1），可以完整查看 `$satp`/`$sscratch`/`$priv` 并稳定命中硬件断点 `hb`；启动时**必须使用 `-kernel bin/ucore.img`**（不能用 `-device loader`，因为 QEMU 6.2.0 内置 OpenSBI v0.9 不会默认跳转到 `0x80200000`）；
> 3. **退出 `make qemu`**：运行到 `K>` 调试监视器提示符后，按 **`Ctrl + A`**，松开后再按 **`X`** 即可优雅退出 QEMU。

> **关于采集目录选择**：
> - **B 和 C 合入 `lab6` 分支后（推荐，作为最终提交截图）**：所有步骤中的 `WORKDIR` 设为 `/home/kyc/project/os/NKUOS-lab6/code`。
> - **若 B/C 尚未合入、你想提前预拍 A-02 ~ A-06**：步骤 1 在 `/home/kyc/project/os/NKUOS-lab6` 拍；步骤 2–6 的 `WORKDIR` 可暂用 `/tmp/lab6_a_verify`（如果重启过 WSL 导致 `/tmp` 清空，可再让我帮你重建一次沙箱或等 B/C 合入后在正式目录拍）。

---

## 步骤 1：采集 `A-01-compile-a-files.png`（现在即可直接拍）

1. 在 WSL 终端执行：

```bash
cd /home/kyc/project/os/NKUOS-lab6
git status -sb
git diff --stat 9941e11..HEAD -- code/
cd code
INC="-Ilibs/ -Ikern/debug/ -Ikern/driver/ -Ikern/trap/ -Ikern/mm/ -Ikern/libs/ -Ikern/sync/ -Ikern/fs/ -Ikern/process -Ikern/schedule -Ikern/syscall"
CFLAGS="-mcmodel=medany -O2 -std=gnu99 -Wno-unused -fno-builtin -Wall -Werror -nostdinc -fno-stack-protector -ffunction-sections -fdata-sections -g $INC"
mkdir -p /tmp/a_obj_shot
for f in kern/schedule/sched.c kern/process/switch.S kern/trap/trap.c kern/trap/trapentry.S kern/syscall/syscall.c; do
  echo "+ cc $f"
  riscv64-unknown-elf-gcc $CFLAGS -c "$f" -o "/tmp/a_obj_shot/$(basename "$f").o"
done
ls -lh /tmp/a_obj_shot/
```

2. **截图验收点**：画面清晰展示：
   - 仓库仅修改分工 A 独立维护的 5 个 `code/` 文件；
   - 5 个文件逐一以 `-Wall -Werror` 零告警编译产出 `.o` 文件。
3. 保存为：`\\wsl.localhost\Ubuntu-22.04\home\kyc\project\os\NKUOS-lab6\report\images\A-01-compile-a-files.png`。

---

## 步骤 2：采集 `A-02-round1-rr-priority-matrix.png`（第一轮 RR 联调）

1. 确认 `$WORKDIR/kern/schedule/sched.c` 中 `sched_init()` 绑定的是 RR 调度器：

```bash
WORKDIR=/home/kyc/project/os/NKUOS-lab6/code   # 未合入前预拍可改为 /tmp/lab6_a_verify
cd "$WORKDIR"
grep -n "sched_class =" kern/schedule/sched.c
```
确认输出为 `sched_class = &default_sched_class;`（若不是，先改回 `&default_sched_class;`）。

2. 运行 `priority`（建议开左右分屏终端，左屏跑 `priority`，右屏跑 `matrix`，一次截全；也可上下连拍后拼接）：

```bash
# 左屏：RR 下的 priority
cd "$WORKDIR"
make clean && make build-priority && make qemu
```
等待约 2 秒看到 `init check memory pass.` 与 `K>` 后，按 `Ctrl+A` 松开再按 `X` 退出。

```bash
# 右屏：RR 下的 matrix
cd "$WORKDIR"
make build-matrix && make qemu
```
等待所有 21 个进程打印 `done!.`、出现 `matrix pass.` 与 `init check memory pass.` 后，按 `Ctrl+A` 松开再按 `X` 退出。

3. **截图验收点**：
   - `priority` 侧可见：`sched class: RR_scheduler`、`++ setup timer interrupts`、5 个子进程 `acc` 数值相近、`sched result: 1 1 1 1 1`、`all user-mode processes have quit.`、`init check memory pass.`；
   - `matrix` 侧可见：多进程交错运行输出、`matrix pass.`、`init check memory pass.`。
4. 保存为：`NKUOS-lab6/report/images/A-02-round1-rr-priority-matrix.png`。

---

## 步骤 3：采集 `A-03-gdb-clock-to-tick.png`（GDB 前半段：时钟中断 → `proc_tick`）

需要**两个 WSL 终端窗口**（终端 1 运行 QEMU，终端 2 运行 `gdb-multiarch`）：

1. **终端 1**（先确保是 RR 调度器并构建 `priority`）：

```bash
WORKDIR=/home/kyc/project/os/NKUOS-lab6/code   # 未合入前预拍可改为 /tmp/lab6_a_verify
cd "$WORKDIR"
make clean && make build-priority
/usr/bin/qemu-system-riscv64 -machine virt -nographic -bios default \
  -kernel bin/ucore.img -gdb tcp::12345 -S
```
此时终端 1 会停住等待 GDB 连接（属于正常现象，不要关闭）。

2. **终端 2** 启动 `gdb-multiarch` 并依次执行下列命令：

```bash
WORKDIR=/home/kyc/project/os/NKUOS-lab6/code   # 与终端 1 保持一致
cd "$WORKDIR"
gdb-multiarch -q bin/kernel \
  -ex 'set arch riscv:rv64' \
  -ex 'target remote localhost:12345'
```

在 `(gdb)` 提示符中依次输入：

```gdb
# (1) 观察 sched_init 绑定 RR_scheduler 与运行队列初始状态
hb sched_init
c
finish
p sched_class
p *sched_class
p *rq
delete breakpoints

# (2) 捕获 U 态子进程（pid >= 3）剩余最后 1 个时间片时的时钟中断
hb interrupt_handler
c
while (current == 0 || current->pid < 3 || current->time_slice != 1)
  c
end
p/x tf->cause
p/x tf->status
p/x tf->epc
p ticks
p current->pid
p current->time_slice
p current->need_resched
delete breakpoints

# (3) 跟踪 sched_class_proc_tick -> RR_proc_tick 耗尽时间片并置位 need_resched
hb sched_class_proc_tick
c
p current->time_slice
p current->need_resched
finish
p current->pid
p current->time_slice
p current->need_resched
delete breakpoints
```

3. **截图验收点**（此时先不要退出 GDB，马上接步骤 4！）：
   - `sched_class` 指向 `default_sched_class`（`"RR_scheduler"`），`rq->max_time_slice = 5`；
   - `tf->cause = 0x8000000000000005`（`IRQ_S_TIMER`），`tf->status` 的 `SPP` 位为 0（U 态）；
   - `sched_class_proc_tick` 执行前 `time_slice = 1, need_resched = 0`，`finish` 后 **`time_slice = 0, need_resched = 1`**。
4. 截取终端 2 画面，保存为：`NKUOS-lab6/report/images/A-03-gdb-clock-to-tick.png`。

---

## 步骤 4：采集 `A-04-gdb-schedule-to-switch.png`（GDB 后半段：`schedule` → `switch_to` → `SYS_gettime`）

紧接步骤 3 的**同一个 GDB 会话**（无需重启 QEMU），在 `(gdb)` 中继续输入：

```gdb
# (4) 跟踪 trap() 返回边界进入 schedule()
hb schedule
c
bt 3
p current->pid
p current->state
p current->need_resched
p rq->proc_num
delete breakpoints

# (5) 跟踪 proc_run() 切换目标进程与根页表
hb proc_run
c
p current->pid
p proc->pid
p/x current->pgdir
p/x proc->pgdir
p rq->proc_num
delete breakpoints

# (6) 跟踪 switch_to() 入口与 ret 前的寄存器/内核栈/satp 切换
hb switch_to
c
p/x $a0
p/x $a1
p/x $sp
p/x $ra
p/x $satp
stepi 28
x/2i $pc
p/x $sp
p/x $ra
delete breakpoints

# (7) 顺带核验 Lab 6 新增系统调用 SYS_gettime (a0=17 -> ticks*10)
hb syscall
c
while (current->tf->gpr.a0 != 17)
  c
end
p current->pid
p/d current->tf->gpr.a0
p ticks
finish
p/d current->tf->gpr.a0
quit
```

（输入 `quit` 后按 `y` 确认结束调试，终端 1 的 QEMU 会随连接断开或按 `Ctrl+C` 退出。）

1. **截图验收点**：
   - `schedule()` 显示当前 `PROC_RUNNABLE`、`need_resched = 1`、`rq->proc_num = 4`；
   - `proc_run()` 显示 `current->pid`（如 3）切换至 `proc->pid`（如 4），且两者 `pgdir` 不同；
   - `switch_to` 入口与 `stepi 28` 到 `ret` 之前，`$sp` 与 `$ra` 已切换为新进程内核栈与 `forkret`（或上次 `switch_to` 返回点），`$satp` 低位 PPN 与新进程 `pgdir >> 12` 一致；
   - `SYS_gettime` 返回值等于 `ticks * 10`。
2. 截取终端 2 画面，保存为：`NKUOS-lab6/report/images/A-04-gdb-schedule-to-switch.png`。

---

## 步骤 5：采集 `A-05-round2-stride-priority.png`（第二轮 Stride 联调）

1. 将 `$WORKDIR/kern/schedule/sched.c` 第 55 行切换为 Stride 调度器：

```bash
WORKDIR=/home/kyc/project/os/NKUOS-lab6/code   # 未合入前预拍可改为 /tmp/lab6_a_verify
cd "$WORKDIR"
sed -i 's/sched_class = &default_sched_class;/sched_class = &stride_sched_class;/' kern/schedule/sched.c
grep -n "sched_class =" kern/schedule/sched.c
```

2. 清理、编译并运行 `priority`：

```bash
make clean && make build-priority && make qemu
```
等待约 2 秒出现 `init check memory pass.` 与 `K>` 后，按 `Ctrl+A` 松开再按 `X` 退出。

3. **截图验收点**：
   - 启动行清晰显示 **`sched class: stride_scheduler`** 与 `++ setup timer interrupts`；
   - 5 个子进程（`set priority to 5..1`）的 `acc` 值按优先级从低到高明显递增（如 `308000 → 476000 → 652000 → 804000 → 956000`）；
   - 可见 `sched result: 1 2 2 3 3`（或相近递增比例）、`all user-mode processes have quit.`、`init check memory pass.`。
4. 保存为：`NKUOS-lab6/report/images/A-05-round2-stride-priority.png`。

---

## 步骤 6：采集 `A-06-make-grade-60.png`（官方 `make grade` 满分）

1. 保持 `$WORKDIR/kern/schedule/sched.c` 为 `stride_sched_class`（注意确保 PATH 中默认 `qemu-system-riscv64` 为 **4.1.1**）：

```bash
WORKDIR=/home/kyc/project/os/NKUOS-lab6/code   # 未合入前预拍可改为 /tmp/lab6_a_verify
cd "$WORKDIR"
qemu-system-riscv64 --version | head -n 1
make grade
```

2. **截图验收点**：画面完整保留以下全部行：
   - `lab6 injection complete`
   - `-RR Scheduler: OK`
   - `-Stride Scheduler: OK`
   - `priority:` 检查 `OK`
   - `-check output: OK`
   - **`Total Score: 60/60`**
3. 保存为：`NKUOS-lab6/report/images/A-06-make-grade-60.png`。

---

## 替换截图后的收尾检查

所有 6 张 PNG 放入 `NKUOS-lab6/report/images/` 后，可执行以下检查确认无漏图：

```bash
ls -lh /home/kyc/project/os/NKUOS-lab6/report/images/A-0*.png
```
并将 [report.md](../report.md) 与 [A-调度框架与时钟切换.md](A-调度框架与时钟切换.md) 中对应的 `[待替换截图]` 字样和 `<!-- [截图占位符 ...] -->` 注释删除后提交即可。
