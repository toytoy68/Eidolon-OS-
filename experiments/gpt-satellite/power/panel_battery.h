#ifndef EIDOLON_PANEL_BATTERY_H
#define EIDOLON_PANEL_BATTERY_H
#include "../ui/panel.h"

/* Strict sysfs attribute parsers. Length is bytes, not a NUL-terminated
 * string. An unavailable or malformed status never implies charging. */
int panel_battery_percent(const char *text,size_t len);
PanelChargeState panel_battery_charge(const char *text,size_t len);

/* Explicit, local power_supply class entry (e.g. "battery"). No scan,
 * writes, hardware control or network. Call off the display/tactile loop;
 * real drivers can block in read(). Result is initialized unavailable even
 * on error. Use panel_set_local_battery() on the UI owner after its tick. */
int panel_battery_linux_read(const char *device,PanelLocalBattery *out);
#endif
