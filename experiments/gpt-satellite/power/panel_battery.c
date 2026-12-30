#include "panel_battery.h"
#include <string.h>
int panel_battery_percent(const char *s,size_t n){
    if(!s||!n||n>4)return -1;
    if(s[n-1]=='\n')n--;
    if(!n||n>3)return -1;
    unsigned v=0;
    for(size_t i=0;i<n;i++){
        if(s[i]<'0'||s[i]>'9')return -1;
        v=v*10u+(unsigned)(s[i]-'0');
    }
    return v<=100?(int)v:-1;
}
PanelChargeState panel_battery_charge(const char *s,size_t n){
    if(!s||!n||n>32)return PANEL_CHARGE_UNKNOWN;
    if(s[n-1]=='\n')n--;
    static const char *names[]={"Unknown","Discharging","Charging","Full","Not charging"};
    for(unsigned i=0;i<sizeof names/sizeof *names;i++)
        if(strlen(names[i])==n&&!memcmp(names[i],s,n))return (PanelChargeState)i;
    return PANEL_CHARGE_UNKNOWN;
}
