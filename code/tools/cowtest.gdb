# 在 make build-cowtest 后执行 make debug，再运行
# riscv64-unknown-elf-gdb -nx -batch -x tools/cowtest.gdb
set pagination off
file bin/kernel
add-symbol-file obj/__user_cowtest.out
target remote :1234

# 从三个 Sv39 级别依次取出页表项，结果放入 $leaf。
define cow_test_pte
    set $root = (pte_t *)$arg0
    set $va = (uintptr_t)$arg1
    set $l1 = (pte_t *)((($root[($va >> 30) & 0x1ff] >> 10) << 12) + va_pa_offset)
    set $l0 = (pte_t *)((($l1[($va >> 21) & 0x1ff] >> 10) << 12) + va_pa_offset)
    set $leaf = $l0[($va >> 12) & 0x1ff]
end

set $data_va = (uintptr_t)&cow_value
set $last_va = (uintptr_t)&last_value
hbreak wakeup_proc if current->pid == 2 && proc->parent == current
continue
delete 1
set $parent_root = current->mm->pgdir
set $child_root = proc->mm->pgdir
cow_test_pte $parent_root $data_va
set $parent_before = $leaf
cow_test_pte $child_root $data_va
set $child_before = $leaf
if (($parent_before & 0x104) != 0x100 || ($child_before & 0x104) != 0x100 || ($parent_before >> 10) != ($child_before >> 10))
    quit 1
end
printf "fork: parent and child share PPN=%#lx, W=0, COW=1\n", $parent_before >> 10

hbreak cow_handle_fault if current->pid == 2 && addr == $data_va
continue
delete 2
finish
cow_test_pte $parent_root $data_va
if (($leaf & 0x104) != 4 || ($leaf >> 10) == ($parent_before >> 10))
    quit 1
end
printf "first shared-page write: parent now uses PPN=%#lx, W=1, COW=0\n", $leaf >> 10

hbreak cow_handle_fault if current->pid == 2 && addr == $last_va
continue
delete 3
cow_test_pte $parent_root $last_va
set $last_ppn = $leaf >> 10
if (pages[$last_ppn - nbase].ref != 1 || ($leaf & 0x104) != 0x100)
    quit 1
end
finish
cow_test_pte $parent_root $last_va
if (($leaf & 0x104) != 4 || ($leaf >> 10) != $last_ppn)
    quit 1
end
printf "last reference: PPN=%#lx retained, W=1, COW=0\n", $leaf >> 10

set $wait_va = (uintptr_t)&exit_status
hbreak user_write_range if current->pid == 2 && addr == $wait_va && prepare
continue
delete 4
cow_test_pte $parent_root $wait_va
set $wait_ppn = $leaf >> 10
if (pages[$wait_ppn - nbase].ref < 2 || ($leaf & 0x104) != 0x100)
    quit 1
end
finish
cow_test_pte $parent_root $wait_va
if (($leaf & 0x104) != 4 || ($leaf >> 10) == $wait_ppn)
    quit 1
end
printf "waitpid writeback: parent PPN=%#lx -> %#lx, W=1, COW=0\n", $wait_ppn, $leaf >> 10
detach
