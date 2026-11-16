// Static arm64 Darwin init stub: prints a line to /dev/console forever. No dyld, no libc.
.text
.balign 4
.global _start
_start:
  adrp x0, _path@PAGE
  add  x0, x0, _path@PAGEOFF
  mov  x1, #1                 // O_WRONLY
  mov  x2, #0
  mov  x16, #5                // open
  svc  #0x80
  b.cs _fail                  // carry set: open failed -> crash init so the kernel panics visibly
  mov  x19, x0
_loop:
  mov  x0, x19
  adrp x1, _msg@PAGE
  add  x1, x1, _msg@PAGEOFF
  mov  x2, #20                 // strlen("UNIXNU USERSPACE OK\n")
  mov  x16, #4                // write
  svc  #0x80
  mov  x0, #0
  mov  x1, #0
  mov  x2, #0
  mov  x3, #0
  adrp x4, _tv@PAGE
  add  x4, x4, _tv@PAGEOFF
  mov  x16, #93               // select(0,0,0,0,&{1s,0}) as a sleep
  svc  #0x80
  b    _loop
_fail:
  brk  #0
.data
.balign 8
_tv: .quad 1, 0
_path: .asciz "/dev/console"
_msg:  .ascii "UNIXNU USERSPACE OK\n"
.balign 8
_results: .quad 0
