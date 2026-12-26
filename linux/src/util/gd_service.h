#pragma once

#include <stdbool.h>
#include <stddef.h>

/* The name is what the desktop portal reads the application from: "ghostdesk". */
#define GD_SERVICE_UNIT "app-ghostdesk.service"
#define GD_SERVICE_OLD "ghostdesk-host.service"

/* Unit of the "0::" line in the text of /proc/<pid>/cgroup; empty when it is no service. */
void gd_service_unit_of(const char *cgroup, char *out, size_t cap);

/* This process runs in the service, under its new or old name. */
bool gd_service_inside(void);

/* systemd answers for this user and the packaged program is there to be started. */
bool gd_service_usable(void);

bool gd_service_active(void);

/* Make sure the unit exists under its name and an enabled old name moves to it. */
bool gd_service_ensure(char *err, size_t cap);

/* Start the unit, or restart it with again. */
bool gd_service_start(bool again, char *err, size_t cap);

bool gd_service_stop(void);

/* "up" goes through the service: the installed or updated program, without any option that asks
 * for a host of its own. */
bool gd_service_wants(int argc, char **argv, const char *self, bool usable);

/* In the service's old name, ask systemd to start the new one and wait to be stopped.
 * True when this process is done and should exit. */
bool gd_service_hand_over(void);
