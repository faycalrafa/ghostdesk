#pragma once

void gd_stop_watch_at(const char *step);
void gd_stop_watch_begin(int ms, void (*late)(void));

#ifdef TR_NEARBY_TEST_HOOKS
void gd_stop_watch_test_exit(void (*fn)(int));
#endif
