// Four exact-stock call-site continuations; no writable state.
// 0055 schedules the event-filter setup before the call, then materializes
// the next callback argument in the two instructions covered by our jump.
#define AP01_MENU_ONE_REPLAY "addi a1,s1,0x6be\n"
#define AP01_MENU_TWO_REPLAY "addi a1,s1,0x6be\n"
#define AP01_MENU_THREE_REPLAY "lui a1,0xa00fd\n"
asm(R"(
.pushsection .text.ap01MenuHooks,"ax",@progbits
.balign 2
.global ap01MenuRegisterOne
ap01MenuRegisterOne:
addi sp,sp,-16
sw ra,12(sp)
call ap01SettingsRegister
lw ra,12(sp)
addi sp,sp,16
)" AP01_MENU_ONE_REPLAY R"(
ret
.global ap01MenuRegisterTwo
ap01MenuRegisterTwo:
addi sp,sp,-16
sw ra,12(sp)
call ap01SettingsRegister
lw ra,12(sp)
addi sp,sp,16
)" AP01_MENU_TWO_REPLAY R"(
ret
.global ap01MenuRegisterThree
ap01MenuRegisterThree:
addi sp,sp,-16
sw ra,12(sp)
call ap01SettingsRegister
lw ra,12(sp)
addi sp,sp,16
)" AP01_MENU_THREE_REPLAY R"(
ret
.global ap01MenuList
ap01MenuList:
addi sp,sp,-16
sw ra,12(sp)
call ap01SettingsList
lw ra,12(sp)
addi sp,sp,16
li a1,0
sw a0,8(s3)
ret
.popsection
)");
