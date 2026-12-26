set pagination off
set confirm off
set remotetimeout 10
file bin/kernel
target remote :36833
break init_main
continue
set $free_before = free_area.nr_free
set $arena_before = arena_pages
printf "[memory before] free=%u arenas=%u total=%u\n", $free_before, $arena_before, $free_before + $arena_before
delete breakpoints

break RR_proc_tick if proc->pid == 3 && proc->time_slice == 1
continue
set $watched = proc
set $queue = &__rq
printf "[tick before] pid=%d slice=%d need=%d queue=%u\n", $watched->pid, $watched->time_slice, $watched->need_resched, $queue->proc_num
bt 4
finish
printf "[tick after] pid=%d slice=%d need=%d\n", $watched->pid, $watched->time_slice, $watched->need_resched
if $watched->time_slice != 0 || $watched->need_resched != 1
  quit 2
end
break RR_enqueue if proc == $watched
continue
printf "[enqueue before] slice=%d queue=%u\n", $watched->time_slice, $queue->proc_num
finish
printf "[enqueue after] slice=%d queue=%u owner=%d\n", $watched->time_slice, $queue->proc_num, $watched->rq == $queue
if $watched->time_slice != 5 || $watched->rq != $queue
  quit 3
end
break RR_pick_next
continue
finish
set $selected = (struct proc_struct *)$a0
printf "[pick] pid=%d queue=%u\n", $selected->pid, $queue->proc_num
break RR_dequeue if proc == $selected
continue
finish
printf "[dequeue] pid=%d queue=%u owner_null=%d\n", $selected->pid, $queue->proc_num, $selected->rq == 0
if $selected->rq != 0
  quit 4
end
break proc_run if proc == $selected
continue
printf "[switch] from=%d to=%d next_slice=%d\n", current->pid, proc->pid, proc->time_slice
delete breakpoints

break kmonitor
continue
printf "[memory after] free=%u arenas=%u total=%u\n", free_area.nr_free, arena_pages, free_area.nr_free + arena_pages
if free_area.nr_free + arena_pages != $free_before + $arena_before
  quit 5
end
printf "[B memory] free pages plus SLOB arenas conserved: PASS\n"
detach
quit
