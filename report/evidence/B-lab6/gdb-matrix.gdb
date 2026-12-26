set pagination off
set confirm off
set remotetimeout 10
file bin/kernel
target remote :57563
break init_main
continue
set $free_before = free_area.nr_free
set $arena_before = arena_pages
printf "[memory before] free=%u arenas=%u total=%u\n", $free_before, $arena_before, $free_before + $arena_before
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
