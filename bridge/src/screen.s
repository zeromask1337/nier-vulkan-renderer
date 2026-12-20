# NVR Screen menu, Windows x64, verified Steam 2021 launch image only.
# Each bridge uses RIP-relative addresses, so image relocation is immaterial.
.intel_syntax noprefix
.text
.global nvr
nvr:
 .ascii "NVR3"
 .long init_table - nvr, read_row - nvr, write_row - nvr, label - nvr
 .long snapshot - nvr, revert - nvr, accept - nvr
 .long boot - nvr, reload - nvr, apply_display - nvr, undo_display - nvr
 .long prepare_change - nvr, update_rows - nvr
 .long config - nvr, use_input - nvr
config: .long 3
.balign 16
# The regular 15 rows, plus one distinct type-0 selector at index 2.
# The eight visible widgets are reused by the game's usual scrolling code.
new_row:
 .short 48,417
 .long 0,0,6,0,17,0

init_table:
 push rsi
 push rdi
 push rcx
 lea rsi, [rip + original_rows]
 lea rdi, [rip + rows]
 lea rbx, [rdi + 12]
 mov [rip + screen_pointer],rdi
 mov ecx,14
 rep movsd
 lea rsi,[rip + new_row]
 mov ecx,7
 rep movsd
 lea rsi,[rip + original_rows + 56]
 mov ecx,92
 rep movsd
 mov DWORD PTR [rip + screen_count],16
 pop rcx
 pop rdi
 pop rsi
 ret

# Read this row from the separate mod state. The original arrays hold
# 49 entries each, beginning at +0xc and +0xd0.
read_row:
 cmp edx,48
 jb read_normal
 ja read_other
 mov eax,[rip + preset]
 mov [rcx + 0xcc],eax
 ret

# A category redraw is requested by the game on open and after rollback.
update_rows:
 cmp edx,3
 jne draw_screen
 mov eax,[rip + preset]
 mov [rcx + 0xcc],eax
 mov DWORD PTR [rcx + 0x190],1
 test eax,eax
 sete al
 mov [rcx + 0x14c],eax
 jmp draw_screen

# Record type 17 uses six new OPTION_PARTS entries. The game's own
# message resolver still handles sizing, glyph layout and selection.
label:
 cmp edx,17
 jne format_value
 add r8d,69
 mov edx,1
 jmp format_value

# Preserve all five game AA values even though the device collapses
# SMAA and Off into a single state when recording the menu snapshot.
snapshot:
 mov eax,[rip + preset]
 mov [rip + prior],eax
 mov ecx,[rip + aa]
 mov [rip + saved_aa],ecx
 lea ebp,[rsi + 3]
 mov eax,ebp
 sub eax,ecx
 cmovs eax,esi
 ret
revert:
 mov edi,[rip + saved_aa]
 mov [rip + aa],edi
 xor eax,eax
 cmp edi,3
 sete al
 mov [rip + smaa],eax
 mov eax,[rip + prior]
 mov [rip + preset],eax
 mov [rbx + 0xcc],eax
 ret
accept:
 mov eax,[rip + preset]
 inc eax
 mov [rip + confirmed],eax
 xor esi,esi
 mov [rbx+8],ecx
 ret
write_row:
 cmp ebx,48
 jb write_normal
 ja write_other
 mov [rsp+0x90],r14
 mov eax,[rdi+0xcc]
 cmp eax,5
 ja no_change
 cmp eax,[rip + preset]
 je no_change
 mov [rip + preset],eax
 jmp prepare_change
prepare_change:
 cmp DWORD PTR [rip + preset],0
 je apply
 mov DWORD PTR [rdi+0x88],4
 mov DWORD PTR [rip + aa],4
 mov DWORD PTR [rip + smaa],0
 jmp apply

# Load the initial FSR value before the game chooses the display. Migrate
# the old NVR forced 848p/960p input to its existing 1440p output.
boot:
 mov eax,[rip + config]
 mov [rip + preset],eax
 mov [rip + prior],eax
 mov rax,[rip + settings]
 mov r10, (848 << 32) + 1504
 cmp rax,r10
 je restore_output
 mov r10, (960 << 32) + 1712
 cmp rax,r10
 jne normal_output
restore_output:
 mov rax, (1440 << 32) + 2560
 mov [rip + settings],rax
normal_output:
 cmp DWORD PTR [rip + preset],0
 je done
 mov DWORD PTR [rip + aa],4
 mov DWORD PTR [rip + smaa],0
done:
 mov eax,[rip + settings]
 ret
reload:
 cmp DWORD PTR [rip + preset],0
 je load_aa
 mov DWORD PTR [rip + aa],4
load_aa:
 mov edx,[rip + aa]
 ret

undo_display:
 mov eax,[rip + prior]
 mov [rip + preset],eax
# RCX addresses the engine's six-word mode record. Keep the saved game
# record at the display resolution. Only the device sees the render grid.
apply_display:
 mov DWORD PTR [rip + signature],0
 mov r10,[rcx]
 mov [rip + output],r10
 mov r11d,[rip + preset]
 cmp r11d,1
 jbe actual_size
 mov eax,[rcx]
 call ratio
 mov r8d,eax
 mov eax,[rcx+4]
 call ratio
 shl rax,32
 or rax,r8
 mov [rcx],rax
actual_size:
 mov rax,[rcx]
 mov [rip + input],rax
 mov DWORD PTR [rip + signature],0x3352564e
 push rcx
 sub rsp,48
 mov [rsp+32],r10
 call run_original
 mov r10,[rsp+32]
 add rsp,48
 pop rcx
 mov [rcx],r10
 ret
ratio:
 # Preserve exact integer gains on four-aligned dimensions such as
 # 1080 / 2 and 1080 / 3. Round fractional ratios to aligned grids.
 lea r9,[rip + scales - 16]
 imul eax,[r9 + 8*r11]
 mov r9d,[r9+8*r11+4]
 xor edx,edx
 div r9d
 test edx,edx
 jne round
 test eax,3
 je precise
round:
 add eax,8
 and eax,-16
precise:
 ret
scales: .long 2,3,10,17,1,2,1,3

# NieR rounds fullscreen buffers to the next physical monitor mode via a
# private cached list. Only retain an exact internal size for this scene.
# DXGI still changes the monitor to the separately selected output mode.
use_input:
 cmp ecx,1
 je keep_requested
 cmp DWORD PTR [rip + preset],0
 je closest_display
 mov rax,[r8]
 cmp rax,[rip + input]
 je keep_requested
 jmp closest_display
