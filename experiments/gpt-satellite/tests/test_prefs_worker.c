#include "../prefs/panel_prefs.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void fresh(PanelState *ui){
    panel_init(ui,0);
    assert(panel_prefs_worker_init(ui,PP_ABSENT,NULL,0)==0);
    assert(ui->prefs_status==PREFS_PENDING&&ui->prefs_dirty&&!ui->prefs_save_requested);
}
static void edit(PanelState *ui){
    assert(panel_set_room(ui,(ui->room+1)%ROOM_COUNT)==0);
}
static void sent(PanelState *ui,uint8_t rec[PANEL_PREFS_BYTES]){
    assert(panel_prefs_encode(ui,rec)==0);
    ui->prefs_save_requested=0;panel_prefs_worker_sent(ui);
    assert(ui->prefs_status==PREFS_SAVING&&ui->prefs_dirty);
}
int main(void){
    PanelState ui;
    uint8_t rec[PANEL_PREFS_BYTES];
    fresh(&ui);sent(&ui,rec);
    assert(panel_prefs_worker_response(&ui,PP_SAVED,1,2,1,rec)==0);
    assert(panel_prefs_worker_response(&ui,PP_SAVED,2,2,0,rec)==0);
    assert(panel_prefs_worker_response(&ui,PP_SAVED,0,0,1,rec)==0);
    assert(ui.prefs_status==PREFS_SAVING&&ui.prefs_dirty);
    assert(panel_prefs_worker_response(&ui,PP_QUOTA,2,2,1,rec)==1);
    assert(ui.prefs_status==PREFS_QUOTA&&ui.prefs_dirty);
    edit(&ui);panel_request_prefs_save(&ui);
    assert(ui.prefs_status==PREFS_PENDING&&ui.prefs_save_requested);
    assert(panel_prefs_worker_response(&ui,PP_QUOTA,2,2,1,rec)==1);
    assert(ui.prefs_status==PREFS_PENDING&&ui.prefs_dirty&&ui.prefs_save_requested);
    assert(panel_prefs_worker_response(&ui,PP_SAVED,2,2,1,rec)==1);
    assert(ui.prefs_status==PREFS_PENDING&&ui.prefs_dirty&&ui.prefs_save_requested);
    sent(&ui,rec);
    assert(panel_prefs_worker_response(&ui,PP_STALE,2,3,1,rec)==0);
    assert(ui.prefs_status==PREFS_SAVING);
    assert(panel_prefs_worker_response(&ui,PP_UNCHANGED,3,3,1,rec)==1);
    assert(ui.prefs_status==PREFS_SAVED&&!ui.prefs_dirty&&!ui.prefs_save_requested);
    PanelState loaded;panel_init(&loaded,0);
    assert(panel_prefs_worker_init(&loaded,PP_LOADED,rec,sizeof rec)==0);
    assert(loaded.prefs_status==PREFS_SAVED&&loaded.room==ui.room);
    rec[12]^=1;assert(panel_prefs_worker_init(&loaded,PP_LOADED,rec,sizeof rec)==-1);
    assert(loaded.room==ui.room&&loaded.prefs_status==PREFS_SAVED);
    const PanelPrefsStatus errors[]={PREFS_INVALID,PREFS_ERROR,PREFS_VERSION,PREFS_CORRUPT,PREFS_UNSAFE,PREFS_UNCERTAIN,PREFS_STALE};
    for(unsigned code=PP_INVALID;code<=PP_STALE;code++){
        fresh(&ui);sent(&ui,rec);
        assert(panel_prefs_worker_response(&ui,code,4,4,1,rec)==1);
        assert(ui.prefs_status==errors[code-PP_INVALID]&&ui.prefs_dirty);
        edit(&ui);panel_request_prefs_save(&ui);
        assert(ui.prefs_save_requested==(code<=PP_IO));
        assert(ui.prefs_status==(code<=PP_IO?PREFS_PENDING:errors[code-PP_INVALID]));
        panel_prefs_worker_dead(&ui);
        assert(!ui.prefs_save_requested&&!panel_prefs_can_save(&ui));
        assert(ui.prefs_status==(code<=PP_IO?PREFS_UNAVAILABLE:errors[code-PP_INVALID]));
        panel_init(&ui,0);
        assert(panel_prefs_worker_init(&ui,code,NULL,0)==0);
        assert(!panel_prefs_can_save(&ui));
        edit(&ui);panel_request_prefs_save(&ui);assert(!ui.prefs_save_requested);
    }
    fresh(&ui);sent(&ui,rec);
    assert(panel_prefs_worker_response(&ui,PP_LOADED,5,5,1,rec)==-1);
    assert(ui.prefs_status==PREFS_SAVING);
    assert(panel_prefs_worker_response(&ui,PP_SUPERSEDED,5,5,1,rec)==1);
    assert(ui.prefs_status==PREFS_PENDING&&ui.prefs_dirty);
    panel_prefs_worker_dead(&ui);assert(ui.prefs_status==PREFS_UNAVAILABLE);
    for(int i=0;i<PREFS_STATUS_COUNT;i++){
        const char *label=panel_prefs_status_text((PanelPrefsStatus)i);
        assert(label&&*label);
        for(int j=0;j<i;j++)assert(strcmp(label,panel_prefs_status_text((PanelPrefsStatus)j)));
    }
    printf("prefs-worker: transitions, refusals, exact ACK, stale ACK, newer edits, quota, startup, 13 labels OK\n");
    return 0;
}
