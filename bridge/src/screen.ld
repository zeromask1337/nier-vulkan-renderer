/* Relative references only. The launch image keeps its original image base. */
OUTPUT_FORMAT(binary)
ENTRY(nvr)
SECTIONS {
  . = 0x18be000;
  .text : { *(.text) }
  /DISCARD/ : { *(*) }
}
original_rows = 0xf65fe0;
screen_pointer = 0xf662a0;
screen_count = 0xf65974;
rows = 0x17aec80;
preset = 0x17aec38;
saved_aa = 0x17aec3c;
prior = 0x17aec40;
confirmed = 0x17aec44;
output = 0x17aec48;
input = 0x17aec50;
signature = 0x17aec58;
settings = 0x14222a0;
aa = 0x14222b8;
smaa = 0x10c545c;
run_original = 0x24d2f0;
format_value = 0x8aace0;
read_normal = 0x8aa1d9;
read_other = 0x8aa5ef;
write_normal = 0x985c98;
write_other = 0x9865ec;
no_change = 0x9865e4;
apply = 0x9863ce;
refresh = 0x9863d6;
apply_size = 0x9863eb;
resume_apply = 0x9863f1;
value_format = 0xd09ff8;
draw_screen = 0x8e4960;
keep_requested = 0x25e712;
closest_display = 0x25e720;
