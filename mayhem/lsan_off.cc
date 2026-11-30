// Leak detection is not a bug class this fleet fuzzes for (SPEC §6.2 item 15).
extern "C" int __lsan_is_turned_off() { return 1; }
