/* SPDX-License-Identifier: GPL-3.0-or-later */
.section .rodata.install_helper,"a",@progbits
.balign 16
.global install_helper_elf
.global install_helper_elf_end
install_helper_elf:
.incbin "bin/install-helper.elf"
install_helper_elf_end:
.section .note.GNU-stack,"",@progbits
