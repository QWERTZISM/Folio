#define _XOPEN_SOURCE 700
#include <cui/cui.h>
#include <cui/cui_app.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
#include <strings.h>
#include <errno.h>
#include <ctype.h>
#include <limits.h>
#include <fcntl.h>
#include "core.h"
#include "editing.h"
#include "theme.h"
#include "lsp.h"
#include "semantic.h"
#include "git_graph.h"
#include "workspace.h"
#include "preview_worker.h"
#include "ui_tokens.h"
#include "ui_dialog.h"
#include "ext_meta.h"
#include "icon_theme.h"
#include "explorer_fs.h"
#include "session_store.h"
#include "result_tag.h"
#include "syntax.h"
#include "collab_client.h"
static IconTheme file_icons;
static bool icons_picker, image_picker, image_open;
static char image_path[4096];
static cui_texture image_texture;
static int image_w,image_h;
static cui_image_view image_view;
static char icons_path[4096];
#include "lsp_edit.h"
#include "terminal_ui.h"
#include "advanced_ui.h"
#include "agent.h"
#include "agent_ui.h"
static WsSearch workspace_search;
static WsHit workspace_hits[WS_LIMIT];
static char workspace_query[128];
static int workspace_case=1;
#include <time.h>
#include "folio_port.h"
#ifdef __GLIBC__
#include <malloc.h>
#endif
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#define CAP (1024*1024)
#define MAX 16
#define PATH 1024
typedef struct { char path[PATH], name[128]; char *code; bool dirty, external; int id, mode, revision, cursor; unsigned long generation, lsp_generation, lsp_epoch; struct stat stamp; } Doc;
typedef struct { Doc d[MAX]; int n, active, serial; bool opening,saving,sidebar,inspector,dark,closing; float split; char path[PATH], msg[160], query[128]; } State;
static State a;
static char root[PATH]=".", filter[128], search[128];
static bool folder_picker, search_panel, find_pending, palette, initialized;
static bool language_picker;static char language_path[PATH];
static void reload_custom_languages(bool announce);
static void create_custom_language(void);
static void import_custom_language(const char *path);
/* gpu_render: off by default. CPU rendering keeps the GL driver (Mesa,
 * LLVM, vendor blobs) out of the process, which is most of Folio's RAM. */
static bool gpu_render=false;
static bool show_open_editors=false, show_filter=false,advanced_mode=false,sidebar_right=false,rail_expanded=FOLIO_UI_RAIL_LABELS_DEFAULT,reduced_motion=false,density_compact=false;
static AdvView *adv_views[MAX];
static int indent=2;
static Job job;
static cui_terminal_buffer console;
static char console_text[256*1024];
static cui_terminal_line console_lines[4096];
static size_t console_seen;
static bool console_ready;
static void console_sync(void){if(console_ready&&job.len>console_seen){cui_terminal_write(&console,job.output+console_seen,(int)(job.len-console_seen));console_seen=job.len;}}
static bool output_panel, minimap=true, command_panel, quick_open,interactive_terminal;
static PreviewWorker preview_worker;
static bool preview_picker, preview_dialog, preview_busy, markdown_open, diff_open, git_commit_open, git_branch_open;
static char preview_path[PATH], preview_text[PREVIEW_CAP], diff_before[CAP], git_message[512], git_branch[128];
static int preview_kind, markdown_id, diff_id, diff_current=-1;
static bool diff_split=true;
static float font_size=FOLIO_TYPE_EDITOR;
static int icon_size=FOLIO_UI_RAIL_ICON_SIZE, ui_size=FOLIO_TYPE_BODY, terminal_size=13;
static bool settings_open, replace_open, commands_open, split_open, complete_open;
static int split_id; static float editor_split=.5f;
static char replacement[256], session_path[PATH], legacy_session_path[PATH];
static char recovery_dir[PATH];
static bool session_save_disabled;
static unsigned long long session_signature;
static unsigned long long last_session_autosave_ms;
static char edit_backup[CAP]; static int backup_id; static bool backup_dirty;
static time_t last_watch;
static bool select_pending;
static char completions[64][80];static int completion_count,completion_id;static size_t completion_start,completion_end;
static char setting_path[PATH];
static Theme theme;

/* Responsive layout state, refreshed from the CUI viewport every frame.
 * Breakpoints only change presentation; they never rewrite saved user
 * preferences such as sidebar visibility or the minimap toggle. */
static float responsive_width=1440,responsive_height=900;
static bool responsive_compact(void){return density_compact||responsive_width<FOLIO_UI_BREAKPOINT_COMPACT;}
static bool responsive_narrow(void){return responsive_width<FOLIO_UI_BREAKPOINT_NARROW;}
/* Header menus collapse to icons below the compact breakpoint (1180px):
 * at 1024px the eight labelled menus plus a 240px search pill overflow and
 * CUI truncates Preview/Language/Terminal ("Pre..."/"La..."/"Ter...") and
 * clips the search pill off-screen. Icon-only menus fit cleanly there, as
 * they already do below 920px. Width-based only: manual Compact density at
 * a wide window keeps labelled menus. */
static bool responsive_header_narrow(void){return responsive_width<FOLIO_UI_BREAKPOINT_COMPACT;}
static bool rail_labels(void);
static bool responsive_tiny(void){return responsive_width<FOLIO_UI_BREAKPOINT_TINY;}
static bool responsive_short(void){return responsive_height<FOLIO_UI_BREAKPOINT_SHORT;}
static bool rail_labels(void){return rail_expanded&&!responsive_narrow();}
static float responsive_clamp(float value,float lo,float hi){return value<lo?lo:value>hi?hi:value;}
static float responsive_sidebar_min(void){return responsive_tiny()?72:responsive_narrow()?88:responsive_compact()?140:FOLIO_UI_SIDEBAR_MIN;}
static float responsive_editor_min(void){return responsive_tiny()?120:responsive_narrow()?160:300;}

static char theme_path[PATH], theme_io[PATH];
static bool theme_open,theme_import,theme_export;
static bool intelligence_open, problems_open, lsp_enabled, lsp_result_open, rename_open, rename_review;
static char rename_name[128];
typedef struct {int id;unsigned long generation;char *after;} RenameTarget;
static RenameTarget rename_targets[MAX];static int rename_count;
static void rename_clear(void){for(int i=0;i<rename_count;i++)free(rename_targets[i].after);rename_count=0;rename_review=false;}
typedef struct {Lsp *ctx;char tool[64];unsigned long epoch;} ServerSlot;
#define SERVER_MAX 6
static ServerSlot server_slots[SERVER_MAX];
static Lsp server_empty,*server_active=&server_empty,*pending_server;
static unsigned long server_epoch;
#define server (*server_active)
static int pending_id,pending_doc,pending_kind,pending_version,pending_cursor;
static time_t pending_since;
static char trusted_root[PATH];
static json_object *language_result;
static GitGraph git_graph; static Job graph_job; static bool graph_open,graph_busy; static int graph_selected=-1; static Job git_info; static bool git_info_busy; static char graph_root[PATH]; static char graph_error[128];
static unsigned long graph_generation,git_info_generation;
static FolioResultTag graph_tag,git_info_tag;
static void git_panel_refresh(void);
static SemanticSpan semantic_spans[8192]; static size_t semantic_count; static int semantic_doc,semantic_version; static unsigned long semantic_generation,semantic_epoch; static bool semantic_enabled=true;
static char server_root[PATH],server_tool[64];
static char synced[CAP];
static int synced_id;
static unsigned long long last_edit_ms, last_sync_check_ms;
static bool perf_profile, perf_focus;
static double perf_editor_ms;
static double perf_now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1000.0+t.tv_nsec/1000000.0;}
static unsigned long long monotonic_ms(void){struct timespec ts;if(clock_gettime(CLOCK_MONOTONIC,&ts))return 0;return (unsigned long long)ts.tv_sec*1000u+(unsigned long long)ts.tv_nsec/1000000u;}

static void persist_theme(void){if(theme_path[0])theme_save(&theme,theme_path);}
static void choose_theme(cui_ctx*ui,int i){theme_builtin(&theme,i);a.dark=theme.dark;cui_set_theme(ui,a.dark?CUI_THEME_DARK:CUI_THEME_LIGHT);persist_theme();}

static int clamp(int n,int lo,int hi){return n<lo?lo:n>hi?hi:n;}
typedef struct {const char *label; cui_key_combo combo;} Binding;
static Binding bindings[]={ {"New document",{CUI_MOD_PRIMARY,CUI_KEY_N}},{"Open file",{CUI_MOD_PRIMARY,CUI_KEY_O}},{"Save",{CUI_MOD_PRIMARY,CUI_KEY_S}},{"Close tab",{CUI_MOD_PRIMARY,CUI_KEY_W}},{"Quick open",{CUI_MOD_PRIMARY,CUI_KEY_P}},{"Toggle sidebar",{CUI_MOD_PRIMARY,CUI_KEY_B}},{"Replace",{CUI_MOD_PRIMARY,CUI_KEY_H}},{"Completion",{CUI_MOD_PRIMARY,CUI_KEY_SPACE}},{"Go to definition",{0,CUI_KEY_F12}},{"Hover information",{CUI_MOD_PRIMARY,CUI_KEY_I}},{"Command palette",{CUI_MOD_PRIMARY|CUI_MOD_SHIFT,CUI_KEY_P}},{"Next tab",{CUI_MOD_PRIMARY,CUI_KEY_TAB}},{"Previous tab",{CUI_MOD_PRIMARY|CUI_MOD_SHIFT,CUI_KEY_TAB}}};
#define BIND_COUNT (sizeof bindings/sizeof bindings[0])
static cui_key_combo defaults[BIND_COUNT]; static char keys_path[PATH];
static bool parse_int_token(const char **cursor, int *out)
{
    char *end;
    long value;

    while (**cursor == ' ' || **cursor == '\t' || **cursor == '\r' ||
           **cursor == '\n')
        (*cursor)++;
    if (!**cursor)
        return false;
    errno = 0;
    value = strtol(*cursor, &end, 10);
    if (errno || end == *cursor || value < INT_MIN || value > INT_MAX)
        return false;
    if (*end && *end != ' ' && *end != '\t' && *end != '\r' && *end != '\n')
        return false;
    *cursor = end;
    *out = (int)value;
    return true;
}

static bool only_whitespace(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    return *p == '\0';
}

static void keys_load(void)
{
    const char *home;
    char buf[512];
    const char *cursor = buf;
    int written;

    for (size_t i = 0; i < BIND_COUNT; i++)
        defaults[i] = bindings[i].combo;
    home = getenv("HOME");
    if (!home)
        return;
    written = snprintf(keys_path, sizeof keys_path, "%s/.folio-keybindings", home);
    if (written < 0 || written >= PATH) {
        keys_path[0] = 0;
        return;
    }
    if (read_text(keys_path, buf, sizeof buf))
        return;
    for (size_t i = 0; i < BIND_COUNT; i++) {
        int mods, key;
        bool duplicate = false;
        if (!parse_int_token(&cursor, &mods) ||
            !parse_int_token(&cursor, &key))
            break;
        if (mods < 0 || mods > 15 || key <= 0 || key >= CUI_KEY_COUNT ||
            (!mods && (key < CUI_KEY_F1 || key > CUI_KEY_F12)))
            continue;
        for (size_t j = 0; j < BIND_COUNT; j++) {
            if (j != i && bindings[j].combo.mods == mods &&
                (int)bindings[j].combo.key == key)
                duplicate = true;
        }
        if (!duplicate)
            bindings[i].combo = (cui_key_combo){mods, key};
    }
}

static void keys_save(void){if(!keys_path[0])return;char b[512];size_t n=0;for(size_t i=0;i<BIND_COUNT;i++){int w=snprintf(b+n,sizeof b-n,"%d %d\n",bindings[i].combo.mods,(int)bindings[i].combo.key);if(w<0||(size_t)w>=sizeof b-n)return;n+=(size_t)w;}atomic_save(keys_path,b);}
static bool key_action(cui_ctx*ui,int i){return cui_shortcut(ui,bindings[i].combo.mods,bindings[i].combo.key);}
static void settings_load(void)
{
    const char *home = getenv("HOME");
    char buf[512];
    const char *cursor = buf;
    int values[14] = {0};
    int count = 0;
    int written;

    if (!home)
        return;
    written = snprintf(setting_path, sizeof setting_path,
                       "%s/.folio-settings", home);
    if (written < 0 || written >= PATH) {
        setting_path[0] = 0;
        return;
    }
    if (read_text(setting_path, buf, sizeof buf))
        return;
    while (count < 14 && parse_int_token(&cursor, &values[count]))
        count++;
    if (count < 8 || !only_whitespace(cursor) ||
        (values[0] != 1 && values[0] != 2))
        return;
    a.dark = values[1] != 0;
    icon_size = clamp(values[2], 16, 40);
    ui_size = clamp(values[3], 10, 20);
    font_size = (float)clamp(values[4], 9, 32);
    terminal_size = clamp(values[5], 9, 28);
    indent = values[6] == 2 ? 2 : 4;
    minimap = values[7] != 0;
    advanced_mode = count > 8 && values[8] != 0;
    sidebar_right = count > 9 && values[9] != 0;
    /* Rail labels are opt-in: a settings file without the key keeps the
     * icons-only default (FOLIO_UI_RAIL_LABELS_DEFAULT). */
    rail_expanded = count > 10 ? values[10] != 0 : FOLIO_UI_RAIL_LABELS_DEFAULT;
    reduced_motion = count > 11 && values[11] != 0;
    density_compact = count > 12 && values[12] != 0;
    gpu_render = count > 13 && values[13] != 0;
}

static void settings_save(void){if(!setting_path[0])return;char b[160];snprintf(b,sizeof b,"2 %d %d %d %d %d %d %d %d %d %d %d %d %d\n",a.dark,icon_size,ui_size,(int)font_size,terminal_size,indent,minimap,advanced_mode,sidebar_right,rail_expanded,reduced_motion,density_compact,gpu_render);if(atomic_save(setting_path,b))snprintf(a.msg,sizeof a.msg,"Could not save settings");}
static void toggle_theme(cui_ctx *ui){choose_theme(ui,a.dark?1:FOLIO_THEME_DEFAULT_DARK);settings_save();}

static int goto_line;
static char quick_query[128];
static char command[512], build_path[PATH];
static float vertical_split=.72f;
static int run_after_build;

static void status(const char *s);
static void run_job(char *const args[],const char *cwd){if(job_start(&job,cwd,args)){run_after_build=0;status("Cannot start command (already running?)");}else {console_seen=0;interactive_terminal=false;output_panel=true;status("Running command");}}

#define ENTRY_MAX 1200
#define TREE_DEPTH 12
typedef struct {char name[256],path[PATH];bool folder;int depth;} Entry;
static Entry entries[ENTRY_MAX];static int entry_count;static char cached_root[PATH];
static char expanded[128][PATH];static int expanded_count;
static bool is_expanded(const char*p){for(int i=0;i<expanded_count;i++)if(!strcmp(expanded[i],p))return true;return false;}
static void toggle_folder(const char*p){for(int i=0;i<expanded_count;i++)if(!strcmp(expanded[i],p)){memmove(expanded[i],expanded[i+1],(size_t)(expanded_count-i-1)*PATH);expanded_count--;cached_root[0]=0;return;}if(expanded_count<128){strcpy(expanded[expanded_count++],p);cached_root[0]=0;}}
static int entry_cmp(const void *a,const void*b){const Entry*x=a,*y=b;if(x->folder!=y->folder)return y->folder-x->folder;return strcasecmp(x->name,y->name);}
static void scan_tree(const char*dirpath,int depth){if(depth>=TREE_DEPTH||entry_count>=ENTRY_MAX)return;DIR*dir=opendir(dirpath);if(!dir)return;size_t capacity=32;Entry*local=malloc(capacity*sizeof *local);if(!local){closedir(dir);return;}int count=0;struct dirent*e;while((e=readdir(dir))&&count<ENTRY_MAX){if(!strcmp(e->d_name,".")||!strcmp(e->d_name,".."))continue;if((size_t)count==capacity){size_t next=capacity*2;if(next>ENTRY_MAX)next=ENTRY_MAX;Entry*tmp=realloc(local,next*sizeof *local);if(!tmp)break;local=tmp;capacity=next;}Entry*x=&local[count];int n=snprintf(x->path,sizeof x->path,"%s/%s",dirpath,e->d_name);if(n<0||n>=PATH)continue;struct stat st;if(lstat(x->path,&st)||(!S_ISDIR(st.st_mode)&&!S_ISREG(st.st_mode)))continue;snprintf(x->name,sizeof x->name,"%s",e->d_name);x->folder=S_ISDIR(st.st_mode);x->depth=depth;count++;}closedir(dir);qsort(local,count,sizeof *local,entry_cmp);for(int i=0;i<count&&entry_count<ENTRY_MAX;i++){entries[entry_count++]=local[i];if(local[i].folder&&is_expanded(local[i].path))scan_tree(local[i].path,depth+1);}free(local);}
static void scan_folder(void){entry_count=0;snprintf(cached_root,sizeof cached_root,"%s",root);scan_tree(root,0);}
#define INDEX_MAX 5000
static char *index_paths[INDEX_MAX];static int index_count;static bool index_limited;
static void index_walk(const char *path,int depth){if(depth>=12||index_count>=INDEX_MAX){index_limited=true;return;}DIR*d=opendir(path);if(!d)return;struct dirent*e;while((e=readdir(d))){if(index_count>=INDEX_MAX){index_limited=true;break;}if(!strcmp(e->d_name,".")||!strcmp(e->d_name,"..")||!strcmp(e->d_name,".git")||!strcmp(e->d_name,"node_modules")||!strcmp(e->d_name,"build")||!strcmp(e->d_name,"_deps"))continue;char p[PATH];int n=snprintf(p,sizeof p,"%s/%s",path,e->d_name);if(n<0||n>=PATH)continue;struct stat st;if(lstat(p,&st))continue;if(S_ISDIR(st.st_mode))index_walk(p,depth+1);else if(S_ISREG(st.st_mode)){char *copy=strdup(p);if(!copy){index_limited=true;break;}index_paths[index_count++]=copy;}}closedir(d);}
static void index_clear(void){for(int i=0;i<index_count;i++){free(index_paths[i]);index_paths[i]=NULL;}index_count=0;}
static void index_refresh(void){index_clear();index_limited=false;index_walk(root,0);}
static const char *base(const char *s){const char *p=strrchr(s,'/');return p?p+1:s;}
static void status(const char *s){snprintf(a.msg,sizeof a.msg,"%s",s);}
static bool contains_ci(const char *text,const char *query){size_t n=strlen(query);if(!n)return true;for(;*text;text++){size_t i=0;while(i<n&&text[i]&&tolower((unsigned char)text[i])==tolower((unsigned char)query[i]))i++;if(i==n)return true;}return false;}

static Doc *current(void){return a.n?&a.d[a.active]:NULL;}
/* Editor selection state, shared with collaboration presence. */
static int editor_selection_doc;
static size_t editor_selection_start, editor_selection_end;
static unsigned long editor_selection_generation;
static const char *doc_display_path(Doc*d){
    const char *path=d->path[0]?d->path:d->name;size_t root_len=strlen(root);
    if(root_len&&!strncmp(path,root,root_len)&&path[root_len]=='/')return path+root_len+1;
    return path;
}
/* Collaboration UI state. Networking, encryption, and CRDT replicas live in
 * folio-collab-host; this code maps explicitly shared documents to local
 * buffers and never saves, commits, or pushes automatically. */
static FolioCollabClient collab_client;
static char collab_helper_path[PATH];
static bool collab_open;
/* Folio Agent (Cline-style). The panel docks on the right of the editor. */
static Agent agent;
static bool agent_open, agent_settings_open;
/* Extensions view in the side bar and the extension editor tab (see the
 * Extensions section further down). */
static bool ext_panel,ext_editor_open,ext_editor_active;
static void extensions_sidebar(cui_ctx*ui);
static void ext_editor(cui_ctx*ui);
static void ext_editor_tab_strip(cui_ctx*ui);
static void ext_icons_end_frame(cui_ctx*ui);
static float agent_ratio=.70f;
static char collab_display_name[65] = "Folio user";
static char collab_relay_url[256] = "ws://127.0.0.1:8765";
static char collab_join_code[1024];
static char collab_invite_code[1024];
static char collab_room_key[64];
typedef struct {int doc;char id[129];unsigned long sent_generation;} CollabMap;
static CollabMap collab_maps[FOLIO_COLLAB_CLIENT_MAX_DOCS];
static size_t collab_map_count;
static Doc *newdoc(void);
static int collab_pending_join_doc;
static unsigned long long collab_last_presence_ms;
static char collab_status[256];

/* Participant initials from the first UTF-8 code point of the first two
 * words (or the first two code points), never splitting a sequence. */
static void collab_initials(const char *name,char out[16]){
    size_t used=0;int taken=0;bool word_start=true;
    for(size_t i=0;name&&name[i]&&taken<2;){
        unsigned char c=(unsigned char)name[i];
        size_t len=c<0x80?1:c<0xe0?2:c<0xf0?3:4;
        if(c==' '||c=='\t'){word_start=true;i++;continue;}
        if(taken==0||word_start){
            if(used+len>=16)break;
            memcpy(out+used,name+i,len);used+=len;taken++;
            word_start=false;
        }
        i+=len;
    }
    if(!taken){memcpy(out,"?",2);return;}
    out[used]=0;
}
static bool collab_random_bytes(unsigned char *out, size_t len){
    int fd=open("/dev/urandom",O_RDONLY);size_t done=0;
    if(fd<0)return false;
    while(done<len){ssize_t n=read(fd,out+done,len-done);if(n<=0){close(fd);return false;}done+=(size_t)n;}
    close(fd);return true;
}
static bool collab_random_hex(char *out,size_t cap,size_t bytes){
    static const char hex[]="0123456789abcdef";unsigned char buffer[32];
    if(bytes>sizeof buffer||cap<bytes*2+1||!collab_random_bytes(buffer,bytes))return false;
    for(size_t i=0;i<bytes;i++){out[i*2]=hex[buffer[i]>>4];out[i*2+1]=hex[buffer[i]&15];}
    out[bytes*2]=0;return true;
}
static bool collab_base64(const unsigned char *data,size_t len,char *out,size_t cap,bool url){
    static const char standard[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    static const char urlsafe[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    const char *table=url?urlsafe:standard;size_t pos=0;
    if(cap<((len+2)/3)*4+1)return false;
    for(size_t i=0;i<len;i+=3){unsigned v=(unsigned)data[i]<<16;int remain=(int)(len-i);if(remain>1)v|=(unsigned)data[i+1]<<8;if(remain>2)v|=data[i+2];out[pos++]=table[(v>>18)&63];out[pos++]=table[(v>>12)&63];out[pos++]=remain>1?table[(v>>6)&63]:'=';out[pos++]=remain>2?table[v&63]:'=';}
    out[pos]=0;return true;
}
static void collab_refresh_helper(void){
    if(folio_collab_helper_path(collab_helper_path,sizeof collab_helper_path))collab_helper_path[0]=0;
}
static bool collab_available(void){return collab_helper_path[0]!=0;}
static void collab_init(void){
    const char *user=getenv("USER");
    folio_collab_client_init(&collab_client);
    if(user&&user[0])snprintf(collab_display_name,sizeof collab_display_name,"%s",user);
    collab_refresh_helper();
}
static Doc *collab_doc_by_id(int id){
    for(int i=0;i<a.n;i++)if(a.d[i].id==id)return &a.d[i];
    return NULL;
}
static CollabMap *collab_map_by_id(const char *id){
    for(size_t i=0;i<collab_map_count;i++)if(!strcmp(collab_maps[i].id,id))return &collab_maps[i];
    return NULL;
}
static CollabMap *collab_map_by_doc(int doc){
    for(size_t i=0;i<collab_map_count;i++)if(collab_maps[i].doc==doc)return &collab_maps[i];
    return NULL;
}
static CollabMap *collab_map_add(int doc,const char *id,unsigned long generation){
    if(collab_map_count>=FOLIO_COLLAB_CLIENT_MAX_DOCS)return NULL;
    CollabMap*m=&collab_maps[collab_map_count++];
    m->doc=doc;snprintf(m->id,sizeof m->id,"%s",id);m->sent_generation=generation;
    return m;
}
static void collab_apply_remote(CollabMap*m,const char *text){
    Doc*d=m?collab_doc_by_id(m->doc):NULL;size_t old_len,new_len,prefix=0,suffix=0;
    if(!d||!text)return;
    if(d->external){snprintf(collab_status,sizeof collab_status,"Sync paused: mapped file changed on disk");return;}
    if(!strcmp(d->code,text)){m->sent_generation=d->generation;return;}
    if(strlen(text)>=CAP){snprintf(collab_status,sizeof collab_status,"Remote document exceeds Folio capacity");return;}
    old_len=strlen(d->code);new_len=strlen(text);
    while(prefix<old_len&&prefix<new_len&&d->code[prefix]==text[prefix])prefix++;
    while(suffix<old_len-prefix&&suffix<new_len-prefix&&d->code[old_len-suffix-1]==text[new_len-suffix-1])suffix++;
    memcpy(edit_backup,d->code,old_len+1);backup_id=d->id;backup_dirty=d->dirty;
    strcpy(d->code,text);d->dirty=true;d->generation++;d->revision++;
    if((size_t)d->cursor>prefix&&suffix&& (size_t)d->cursor>=old_len-suffix)d->cursor=(int)(new_len-suffix+(size_t)d->cursor-(old_len-suffix));
    else if((size_t)d->cursor>new_len)d->cursor=(int)new_len;
    m->sent_generation=d->generation;last_edit_ms=monotonic_ms();
    status("Collaboration update applied to buffer; not saved");
}
static void collab_tick(void){
    if(!collab_client.active)return;
    folio_collab_client_poll(&collab_client);
    for(size_t i=0;i<collab_client.event_count;i++){
        FolioCollabClientEvent*e=&collab_client.events[i];
        if(e->kind==FOLIO_COLLAB_EVENT_DOCUMENT&&collab_pending_join_doc&&!collab_map_by_id(e->doc_id)){
            Doc*target=collab_doc_by_id(collab_pending_join_doc);
            collab_pending_join_doc=0;
            if(target&&collab_map_add(target->id,e->doc_id,target->generation))
                folio_collab_client_map(&collab_client,e->doc_id);
            else snprintf(collab_status,sizeof collab_status,"Shared document could not be mapped (limit reached)");
        }else if(e->kind==FOLIO_COLLAB_EVENT_REMOTE_TEXT){
            CollabMap*m=collab_map_by_id(e->doc_id);
            if(m)collab_apply_remote(m,e->text);
        }else if(e->kind==FOLIO_COLLAB_EVENT_KEY_ROTATED){
            if(e->text)snprintf(collab_room_key,sizeof collab_room_key,"%s",e->text);
            collab_invite_code[0]=0;
            snprintf(collab_status,sizeof collab_status,"Room key rotated to epoch %lld; create new invites",collab_client.epoch);
        }else if(e->kind==FOLIO_COLLAB_EVENT_ROOM_DELETED){
            snprintf(collab_status,sizeof collab_status,"Room deleted by owner");
        }else if(e->kind==FOLIO_COLLAB_EVENT_ERROR){
            snprintf(collab_status,sizeof collab_status,"%s",e->message);
        }
    }
    folio_collab_client_clear_events(&collab_client);
    if(strcmp(collab_client.role,"viewer"))for(size_t i=0;i<collab_map_count;i++){
        CollabMap*m=&collab_maps[i];Doc*d=collab_doc_by_id(m->doc);
        if(!d||d->generation==m->sent_generation)continue;
        if(strlen(d->code)>256*1024){snprintf(collab_status,sizeof collab_status,"Shared document exceeds 256 KiB prototype limit");}
        else if(!folio_collab_client_local_edit(&collab_client,m->id,d->code))m->sent_generation=d->generation;
    }
    unsigned long long now=monotonic_ms();
    Doc*d=current();CollabMap*current_map=d?collab_map_by_doc(d->id):NULL;
    if(d&&current_map&&now-collab_last_presence_ms>=500){
        size_t cursor=(size_t)clamp(d->cursor,0,(int)strlen(d->code));
        size_t start=cursor,end=cursor;
        if(editor_selection_doc==d->id&&editor_selection_generation==d->generation){start=editor_selection_start;end=editor_selection_end;}
        folio_collab_client_presence(&collab_client,current_map->id,cursor,start,end,now-last_edit_ms<2000);
        collab_last_presence_ms=now;
    }
}
static bool collab_share_current(void){
    Doc*d=current();char random[33];
    if(!d||!collab_client.active){status("Open a document and join a room first");return false;}
    if(strlen(d->code)>256*1024){status("Shared document exceeds 256 KiB prototype limit");return false;}
    if(collab_map_by_doc(d->id)){status("Current document is already shared");return false;}
    if(collab_map_count>=FOLIO_COLLAB_CLIENT_MAX_DOCS){status("Shared document limit reached");return false;}
    if(!collab_random_hex(random,sizeof random,16))return false;
    char doc_id[129];snprintf(doc_id,sizeof doc_id,"doc-%s",random);
    if(folio_collab_client_share(&collab_client,doc_id,doc_display_path(d),d->code)){status("Could not share current document");return false;}
    collab_map_add(d->id,doc_id,d->generation);
    snprintf(collab_status,sizeof collab_status,"Sharing %s",doc_display_path(d));
    return true;
}
static void collab_map_room_document(const FolioCollabClientDocument *shared){
    Doc*target;const char*name;
    if(!shared||collab_map_by_id(shared->doc_id))return;
    if(collab_map_count>=FOLIO_COLLAB_CLIENT_MAX_DOCS){status("Shared document limit reached");return;}
    target=newdoc();
    if(!target)return;
    name=strrchr(shared->display_path,'/');
    name=name?name+1:shared->display_path;
    if(name[0])snprintf(target->name,sizeof target->name,"%s",name);
    if(!collab_map_add(target->id,shared->doc_id,target->generation)){status("Shared document limit reached");return;}
    if(folio_collab_client_map(&collab_client,shared->doc_id))status("Could not map shared document");
    else snprintf(collab_status,sizeof collab_status,"Mapped %s to a new tab; remote edits will mark it dirty",target->name);
}
static void collab_unmap_document(const char *doc_id){
    for(size_t i=0;i<collab_map_count;i++)if(!strcmp(collab_maps[i].id,doc_id)){
        memmove(&collab_maps[i],&collab_maps[i+1],(collab_map_count-i-1)*sizeof collab_maps[0]);
        collab_map_count--;
        snprintf(collab_status,sizeof collab_status,"Unmapped locally; the document remains shared in the room");
        return;
    }
}
static void collab_create_room(void){
    Doc*d=current();char room[33],auth[65];unsigned char key[32];
    collab_refresh_helper();
    if(!collab_available()){status("Collaboration helper is not installed");return;}
    if(!d){status("Open a document to share first");return;}
    if(collab_client.active){status("Leave the current room first");return;}
    if(!collab_random_hex(room,sizeof room,16)||!collab_random_hex(auth,sizeof auth,32)||!collab_random_bytes(key,sizeof key)||!collab_base64(key,sizeof key,collab_room_key,sizeof collab_room_key,false)){status("Could not generate room credentials");return;}
    if(folio_collab_client_start(&collab_client,collab_helper_path,collab_relay_url,room,collab_display_name,"owner",auth,collab_room_key,1)){snprintf(collab_status,sizeof collab_status,"%s",collab_client.error);return;}
    collab_invite_code[0]=0;
    collab_share_current();
}
static bool collab_query_value(const char *query,const char *name,char *out,size_t cap){
    size_t name_len=strlen(name);const char*p=query;
    while(p&&*p){const char*amp=strchr(p,'&');size_t len=amp?(size_t)(amp-p):strlen(p);if(len>name_len&&p[name_len]=='='&&!strncmp(p,name,name_len)){size_t value_len=len-name_len-1;if(value_len>=cap)return false;memcpy(out,p+name_len+1,value_len);out[value_len]=0;return true;}p=amp?amp+1:NULL;}
    return false;
}
static void collab_join_room(void){
    Doc*d=current();char code[1024],*query,*slash,room[129],role[16],auth[129],key[64],relay[256],transport[8]="ws",epoch_text[24]="1";
    collab_refresh_helper();
    if(!collab_available()){status("Collaboration helper is not installed");return;}
    if(!d){status("Open a document to map to the shared document");return;}
    if(collab_client.active){status("Leave the current room first");return;}
    snprintf(code,sizeof code,"%s",collab_join_code);
    if(strncmp(code,"folio-collab://",15)){status("Invalid collaboration invite code");return;}
    query=strchr(code,'?');slash=strchr(code+15,'/');
    if(!query||!slash||slash>query||slash==code+15||query==slash+1){status("Invalid collaboration invite code");return;}
    if((size_t)(slash-(code+15))>=sizeof relay||(size_t)(query-slash-1)>=sizeof room){status("Invalid collaboration invite code");return;}
    memcpy(relay,code+15,(size_t)(slash-(code+15)));relay[slash-(code+15)]=0;
    memcpy(room,slash+1,(size_t)(query-slash-1));room[query-slash-1]=0;
    if(!collab_query_value(query+1,"role",role,sizeof role)||!collab_query_value(query+1,"auth",auth,sizeof auth)||!collab_query_value(query+1,"key",key,sizeof key)){status("Invalid collaboration invite code");return;}
    collab_query_value(query+1,"transport",transport,sizeof transport);collab_query_value(query+1,"epoch",epoch_text,sizeof epoch_text);
    if(strcmp(transport,"ws")&&strcmp(transport,"wss")){status("Invalid collaboration invite transport");return;}
    for(char*p=key;*p;p++){if(*p=='-')*p='+';else if(*p=='_')*p='/';}
    while(strlen(key)%4){size_t len=strlen(key);if(len+1>=sizeof key){status("Invalid collaboration invite key");return;}key[len]='=';key[len+1]=0;}
    snprintf(collab_relay_url,sizeof collab_relay_url,"%s://%s",transport,relay);
    snprintf(collab_room_key,sizeof collab_room_key,"%s",key);
    collab_pending_join_doc=d->id;collab_map_count=0;
    if(folio_collab_client_start(&collab_client,collab_helper_path,collab_relay_url,room,collab_display_name,role,auth,key,atoll(epoch_text))){snprintf(collab_status,sizeof collab_status,"%s",collab_client.error);collab_pending_join_doc=0;}
}
static void collab_make_invite(const char *role){
    char auth[65],key_url[64];unsigned char key[32];const char*host=collab_relay_url;const char*transport="ws";
    if(!collab_client.active||strcmp(collab_client.role,"owner"))return;
    if(!collab_random_hex(auth,sizeof auth,32)){status("Could not generate invite");return;}
    /* Re-encode the room key URL-safely by decoding the stored standard
     * base64 through a tiny local conversion of +, /, and padding. */
    snprintf(key_url,sizeof key_url,"%s",collab_room_key);
    for(char*p=key_url;*p;p++){if(*p=='+')*p='-';else if(*p=='/')*p='_';else if(*p=='=')*p=0;}
    (void)key;
    if(strncmp(host,"wss://",6)==0){host+=6;transport="wss";}else if(strncmp(host,"ws://",5)==0)host+=5;
    if(folio_collab_client_register_invite(&collab_client,role,auth,7*86400,0)){status("Could not register invite");return;}
    snprintf(collab_invite_code,sizeof collab_invite_code,"folio-collab://%s/%s?role=%s&auth=%s&key=%s&transport=%s&epoch=%lld",host,collab_client.room_id,role,auth,key_url,transport,collab_client.epoch?collab_client.epoch:1);
    snprintf(collab_status,sizeof collab_status,"%s invite created; expires in 7 days; treat the code as a secret",role);
}
static void collab_leave(void){
    folio_collab_client_close(&collab_client);
    collab_map_count=0;collab_pending_join_doc=0;collab_invite_code[0]=0;
    snprintf(collab_status,sizeof collab_status,"Left collaboration room");
}
static void collab_panel(cui_ctx*ui){
    cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.bg=CUI_COLOR_SURFACE_MUTED,.pad=responsive_tiny()?10:14,.gap=10,){
        cui_row(ui,.gap=8,.wrap=true){cui_heading(ui,"Collaboration",2);cui_spacer(ui);if(cui_button(ui,"Close",.icon=CUI_ICON_X,.variant=CUI_BUTTON_GHOST))collab_open=false;}
        cui_scroll(ui,.id="collab-scroll",.height=CUI_FILL){cui_column(ui,.gap=10){
        cui_secondary(ui,"Encrypted document/presence payloads. Plain ws:// is loopback-only; use wss:// for a self-hosted relay. Remote edits mark buffers dirty and never save automatically.");
        if(!collab_available())cui_text(ui,"Helper not installed. Build with FOLIO_COLLAB_HOST=ON.",.color=CUI_RGB(0xef7777));
        else cui_textf(ui,"Helper: %s",collab_helper_path);
        cui_text(ui,"Display name");cui_input(ui,"collab-name",collab_display_name,sizeof collab_display_name,.placeholder="Display name");
        cui_text(ui,"Relay");cui_input(ui,"collab-relay",collab_relay_url,sizeof collab_relay_url,.placeholder="ws://127.0.0.1:8765 or wss://relay.example:8765");
        if(!collab_client.active){
            if(cui_button(ui,"Create room and share current document",.icon=CUI_ICON_USERS,.variant=CUI_BUTTON_PRIMARY))collab_create_room();
            cui_text(ui,"Invite code");cui_textarea(ui,"collab-join-code",collab_join_code,sizeof collab_join_code,.placeholder="folio-collab://127.0.0.1:8765/...",.height=72);
            cui_secondary(ui,"Joining maps the first shared document onto the current buffer (replacing its contents). Further shared documents stay unmapped until you map them to new tabs.");
            if(cui_button(ui,"Join room",.icon=CUI_ICON_CHECK))collab_join_room();
        }else{
            cui_textf(ui,"Room %s  /  %s  /  %s  /  epoch %lld",collab_client.room_id,collab_client.role,collab_client.state,collab_client.epoch?collab_client.epoch:1);
            cui_textf(ui,"Offline queue: %lld",collab_client.queued);
            cui_textf(ui,"Shared documents: %zu mapped / %zu in room",collab_map_count,collab_client.document_count);
            cui_secondary(ui,"Your room role applies to every shared document. Unmapping is local only; it does not remove a document from the room.");
            for(size_t i=0;i<collab_client.document_count;i++){
                FolioCollabClientDocument*shared=&collab_client.documents[i];
                CollabMap*m=collab_map_by_id(shared->doc_id);
                Doc*d=m?collab_doc_by_id(m->doc):NULL;
                cui_push_id_int(ui,(int)i+2000);
                cui_row(ui,.gap=8,.wrap=true){
                    cui_textf(ui,"%s%s",shared->display_path[0]?shared->display_path:shared->doc_id,m?(d&&d->dirty?"  (mapped, dirty)":"  (mapped)"):"  (unmapped)");
                    cui_spacer(ui);
                    if(m){if(cui_button(ui,"Unmap"))collab_unmap_document(shared->doc_id);}
                    else if(cui_button(ui,"Map to new tab"))collab_map_room_document(shared);
                }
                cui_pop_id(ui);
            }
            cui_text(ui,"Participants",.font=CUI_FONT_MEDIUM);
            for(size_t i=0;i<collab_client.peer_count;i++){
                FolioCollabClientPeer*p=&collab_client.peers[i];
                char initials[16];collab_initials(p->display_name,initials);cui_textf(ui,"%s  %s  (%s)%s",initials,p->display_name,p->role,p->doc_id[0]?"  cursor ":"");
                if(p->doc_id[0])cui_secondary(ui,p->typing?"typing":"present");
                if(!strcmp(collab_client.role,"owner")&&strcmp(p->role,"owner")&&strcmp(p->sender_id,collab_client.sender_id)){
                    cui_push_id_int(ui,(int)i+1000);
                    if(cui_button(ui,"Revoke access",.variant=CUI_BUTTON_DANGER)){folio_collab_client_revoke_peer(&collab_client,p->sender_id);snprintf(collab_status,sizeof collab_status,"Revoking %s; rotate the room key to exclude retained keys",p->display_name);}
                    cui_pop_id(ui);
                }
            }
            if(!strcmp(collab_client.role,"owner")){
                cui_row(ui,.gap=8,.wrap=true){
                    if(cui_button(ui,"Editor invite"))collab_make_invite("editor");
                    if(cui_button(ui,"Viewer invite"))collab_make_invite("viewer");
                }
                if(collab_invite_code[0])cui_textarea(ui,"collab-invite-code",collab_invite_code,sizeof collab_invite_code,.height=72);
                cui_row(ui,.gap=8,.wrap=true){
                    if(cui_button(ui,"Rotate room key")){if(folio_collab_client_rotate_key(&collab_client))status("Could not rotate room key");else snprintf(collab_status,sizeof collab_status,"Rotating room key; existing invites will stop working");}
                    if(cui_button(ui,"Delete room",.variant=CUI_BUTTON_DANGER)){if(folio_collab_client_delete_room(&collab_client))status("Could not delete room");else snprintf(collab_status,sizeof collab_status,"Deleting room and relay history");}
                }
            }
            cui_row(ui,.gap=8,.wrap=true){
                if(strcmp(collab_client.role,"viewer")&&cui_button(ui,"Share current document"))collab_share_current();
                if(!strcmp(collab_client.state,"offline")){if(cui_button(ui,"Reconnect"))folio_collab_client_reconnect(&collab_client);}
                else if(cui_button(ui,"Pause sync"))folio_collab_client_disconnect(&collab_client);
                if(cui_button(ui,"Leave",.variant=CUI_BUTTON_DANGER))collab_leave();
            }
            if(!strcmp(collab_client.role,"viewer"))cui_secondary(ui,"Viewer role: mapped documents are read-only in the classic editor and the relay rejects updates.");
        }
        if(collab_client.error[0])cui_text(ui,collab_client.error,.color=CUI_RGB(0xef7777));
        if(collab_status[0])cui_secondary(ui,collab_status);
        }}
    }
}
static Doc *newdoc(void){ext_editor_active=false;if(a.n==MAX){status("Tab limit reached");return NULL;} Doc *d=&a.d[a.n];memset(d,0,sizeof *d);d->code=malloc(CAP);if(!d->code){status("Out of memory");return NULL;}d->code[0]=0;d->id=++a.serial;snprintf(d->name,sizeof d->name,"Untitled-%d.c",d->id);a.active=a.n++;return d;}
static int detect(Doc*d){return syntax_detect_language(d->name,d->code);}
static int mode(Doc*d){return d->mode?d->mode:detect(d);}
static const char*lang(Doc*d){const char*classic=syntax_classic_language(mode(d));return classic?classic:"text";}
static bool doc_uses_advanced(Doc*d){return advanced_mode||syntax_classic_language(mode(d))==NULL;}
static bool doc_read_only(Doc*d){return collab_client.active&&!strcmp(collab_client.role,"viewer")&&collab_map_by_doc(d->id)!=NULL;}
static bool same_file_identity(const struct stat *a, const struct stat *b)
{
    return a->st_dev == b->st_dev && a->st_ino == b->st_ino;
}

static bool same_file_stamp(const struct stat *a, const struct stat *b)
{
    return same_file_identity(a, b) && a->st_size == b->st_size &&
           FOLIO_MTIME_SEC(*a) == FOLIO_MTIME_SEC(*b) &&
           FOLIO_MTIME_NSEC(*a) == FOLIO_MTIME_NSEC(*b);
}

static bool canonical_destination(const char *path, char *out, size_t cap)
{
    char *resolved = realpath(path, NULL);
    const char *slash;
    const char *name;
    char parent[PATH];
    char *resolved_parent;
    int written;

    if (resolved) {
        bool ok = strlen(resolved) < cap;
        if (ok)
            strcpy(out, resolved);
        free(resolved);
        return ok;
    }
    slash = strrchr(path, '/');
    name = slash ? slash + 1 : path;
    if (!*name || !strcmp(name, ".") || !strcmp(name, ".."))
        return false;
    if (!slash)
        snprintf(parent, sizeof parent, ".");
    else if (slash == path)
        snprintf(parent, sizeof parent, "/");
    else {
        size_t length = (size_t)(slash - path);
        if (length >= sizeof parent)
            return false;
        memcpy(parent, path, length);
        parent[length] = '\0';
    }
    resolved_parent = realpath(parent, NULL);
    if (!resolved_parent)
        return false;
    written = snprintf(out, cap, "%s%s%s", resolved_parent,
                       strcmp(resolved_parent, "/") ? "/" : "", name);
    free(resolved_parent);
    return written >= 0 && (size_t)written < cap;
}

static void load(const char *p)
{
    ext_editor_active=false; /* opening a file shows it, not the extension tab */
    char *canonical = realpath(p, NULL);
    struct stat stamp;
    static char buf[CAP];
    Doc *d;

    if (!canonical) {
        status("Cannot resolve file");
        return;
    }
    if (strlen(canonical) >= PATH) {
        free(canonical);
        status("Path too long");
        return;
    }
    if (stat(canonical, &stamp) == 0) {
        for (int i = 0; i < a.n; i++) {
            if (a.d[i].path[0] &&
                (!strcmp(a.d[i].path, canonical) ||
                 same_file_identity(&a.d[i].stamp, &stamp))) {
                a.active = i;
                free(canonical);
                return;
            }
        }
    }
    if (a.n == MAX) {
        free(canonical);
        status("Tab limit reached");
        return;
    }
    if (read_text_stamp(canonical, buf, sizeof buf, &stamp)) {
        free(canonical);
        status("Cannot read text file or file too large");
        return;
    }
    d = newdoc();
    if (d) {
        strcpy(d->code, buf);
        strcpy(d->path, canonical);
        snprintf(d->name, sizeof d->name, "%.127s", base(canonical));
        d->stamp = stamp;
        status("File opened");
    }
    free(canonical);
}

static void save(Doc *d, const char *p)
{
    char dest[PATH];
    struct stat dest_stamp;
    struct stat replacement;
    struct stat current;
    bool dest_exists;
    bool same_as_current = false;

    if (!d || !p || strlen(p) >= PATH)
        return;
    if (!canonical_destination(p, dest, sizeof dest)) {
        status("Cannot resolve save destination");
        return;
    }
    dest_exists = stat(dest, &dest_stamp) == 0;
    for (int i = 0; i < a.n; i++) {
        Doc *other = &a.d[i];
        if (other == d || !other->path[0])
            continue;
        if (!strcmp(other->path, dest) ||
            (dest_exists && same_file_identity(&other->stamp, &dest_stamp))) {
            status("File already open in another tab");
            return;
        }
    }
    if (d->path[0] &&
        (!strcmp(dest, d->path) ||
         (dest_exists && same_file_identity(&d->stamp, &dest_stamp))))
        same_as_current = true;
    if (same_as_current &&
        (!dest_exists || !same_file_stamp(&dest_stamp, &d->stamp)))
        d->external = true;
    if (d->external && same_as_current) {
        status("File changed on disk; reload or Save As");
        return;
    }
    if (atomic_save_stamp(dest, d->code, &replacement)) {
        status("Save failed; original preserved");
        return;
    }
    strcpy(d->path, dest);
    snprintf(d->name, sizeof d->name, "%.127s", base(dest));
    d->lsp_epoch = 0;
    if (stat(dest, &current) != 0 || !same_file_stamp(&current, &replacement)) {
        if (stat(dest, &current) == 0)
            d->stamp = current;
        d->dirty = true;
        d->external = true;
        status("File changed during save; buffer kept dirty");
        return;
    }
    d->stamp = replacement;
    d->dirty = false;
    d->external = false;
    status("Saved");
}

static void save_current(void){Doc*d=current();if(!d)return;if(d->path[0])save(d,d->path);else a.saving=true;}
static void save_all(void){int saved=0,unsaved=0;for(int i=0;i<a.n;i++){Doc*d=&a.d[i];if(!d->dirty)continue;if(!d->path[0]){unsaved++;continue;}save(d,d->path);if(!d->dirty)saved++;else unsaved++;}char msg[120];snprintf(msg,sizeof msg,"Saved %d; %d still require Save As or retry",saved,unsaved);status(msg);}
static void advanced_free_closed(void);
static void release_memory(void){
#ifdef __GLIBC__
malloc_trim(0);
#endif
}
static void close_doc(void){if(!a.n)return;free(a.d[a.active].code);memmove(&a.d[a.active],&a.d[a.active+1],(size_t)(a.n-a.active-1)*sizeof(Doc));--a.n;memset(&a.d[a.n],0,sizeof(Doc));if(a.active>=a.n)a.active=a.n?a.n-1:0;advanced_free_closed();release_memory();}
static void request_close(void){if(current()&&current()->dirty)a.closing=true;else close_doc();}
static bool fs_dialog_open; static int fs_action; static char fs_target[PATH],fs_name[256],fs_error[160];
static void fs_begin(int action,const char *path){fs_action=action;fs_dialog_open=true;fs_error[0]=0;snprintf(fs_target,sizeof fs_target,"%s",path);fs_name[0]=0;if(action==2)snprintf(fs_name,sizeof fs_name,"%.255s",base(path));if(action==3)snprintf(fs_name,sizeof fs_name,"%.245s.copy",base(path));}
static bool fs_affects_open_tab(const char *canonical_target) {
    for (int i = 0; i < a.n; i++) {
        if (!a.d[i].path[0])
            continue;
        if (folio_fs_path_is_within(a.d[i].path, canonical_target))
            return true;
    }
    return false;
}

static void fs_execute(void) {
    char canonical[PATH];
    char destination[PATH];

    if (folio_fs_canonical_target(fs_target, canonical, sizeof canonical) != 0) {
        snprintf(fs_error, sizeof fs_error, "Invalid or missing target");
        return;
    }
    if ((fs_action == FOLIO_FS_RENAME || fs_action == FOLIO_FS_DELETE) &&
        fs_affects_open_tab(canonical)) {
        snprintf(fs_error, sizeof fs_error,
                 fs_action == FOLIO_FS_RENAME
                     ? "Close affected tabs before renaming"
                     : "Close affected editor tabs first");
        return;
    }
    if (folio_fs_execute((FolioFsAction)fs_action, fs_target, fs_name,
                         destination, sizeof destination) != 0) {
        if (errno == EINVAL && fs_action != FOLIO_FS_DELETE)
            snprintf(fs_error, sizeof fs_error, "Enter a single valid file name");
        else
            snprintf(fs_error, sizeof fs_error, "%s", strerror(errno));
        return;
    }
    if (fs_action == FOLIO_FS_CREATE_FILE)
        load(destination);
    cached_root[0] = 0;
    index_clear();
    fs_dialog_open = false;
    status("File operation completed");
}

static void fs_dialog(cui_ctx *ui){const char *titles[]={"New file","New folder","Rename","Duplicate file","Delete permanently"};cui_dialog(ui,titles[fs_action],&fs_dialog_open,.width=480){cui_secondary(ui,fs_target);if(fs_action==4)cui_secondary(ui,"Permanent deletion. Only empty directories can be deleted.");else cui_input(ui,"file-name",fs_name,sizeof fs_name,.placeholder="Name");if(fs_error[0])cui_text(ui,fs_error,.color=CUI_RGB(0xef7777));cui_dialog_footer(ui){if(cui_button(ui,"Cancel",.icon=CUI_ICON_X))fs_dialog_open=false;if(cui_button(ui,fs_action==4?"Delete":"Confirm",.icon=fs_action==4?CUI_ICON_TRASH_2:CUI_ICON_CHECK,.variant=CUI_BUTTON_PRIMARY))fs_execute();}}}
static void fs_menu(cui_ctx *ui,const char *path,bool folder,bool is_root){cui_context_menu(ui,"file-context"){if(cui_menu_item(ui,"New file",.icon=CUI_ICON_PLUS))fs_begin(0,path);if(cui_menu_item(ui,"New folder",.icon=CUI_ICON_FOLDER))fs_begin(1,path);if(!is_root){cui_menu_separator(ui);if(cui_menu_item(ui,"Rename",.icon=CUI_ICON_PENCIL))fs_begin(2,path);if(cui_menu_item(ui,"Duplicate",.icon=CUI_ICON_COPY,.disabled=folder))fs_begin(3,path);if(cui_menu_item(ui,"Delete",.icon=CUI_ICON_TRASH_2,.danger=true))fs_begin(4,path);}}}
static void snapshot(Doc*d){memcpy(edit_backup,d->code,strlen(d->code)+1);backup_id=d->id;backup_dirty=d->dirty;}
static void undo_external(void){Doc*d=current();if(!d||d->id!=backup_id){status("No bulk edit snapshot");return;}strcpy(d->code,edit_backup);d->dirty=backup_dirty;d->generation++;last_edit_ms=monotonic_ms();d->revision++;backup_id=0;status("Bulk edit reverted");}
static void replace_text(bool all){Doc*d=current();if(!d||!search[0])return;snapshot(d);int n=edit_replace(d->code,CAP,search,replacement,all,all?0:(size_t)clamp(d->cursor,0,(int)strlen(d->code)));if(n>0){d->dirty=true;d->generation++;last_edit_ms=monotonic_ms();d->revision++;char b[80];snprintf(b,sizeof b,"Replaced %d occurrence(s)",n);status(b);}else {backup_id=0;status(n<0?"Replacement exceeds capacity":"No match after caret");}}
static void trim_text(void){Doc*d=current();if(!d)return;snapshot(d);if(edit_trim(d->code)){d->dirty=true;d->generation++;last_edit_ms=monotonic_ms();d->revision++;status("Trailing whitespace removed");}else {backup_id=0;status("No trailing whitespace");}}
static void watch_files(void){time_t now=time(NULL);if(now==last_watch)return;last_watch=now;for(int i=0;i<a.n;i++){Doc*d=&a.d[i];if(!d->path[0]||d->external)continue;struct stat st;if(stat(d->path,&st)||FOLIO_MTIME_SEC(st)!=FOLIO_MTIME_SEC(d->stamp)||FOLIO_MTIME_NSEC(st)!=FOLIO_MTIME_NSEC(d->stamp)||st.st_size!=d->stamp.st_size||st.st_ino!=d->stamp.st_ino){d->external=true;status("File changed on disk; use Reload or Save As");}}}
static void reload_current(void){Doc*d=current();if(!d||!d->path[0])return;if(d->dirty){status("Save As or close dirty document before reloading");return;}static char b[CAP];struct stat stamp;if(read_text_stamp(d->path,b,sizeof b,&stamp)){status("Reload failed");return;}strcpy(d->code,b);d->stamp=stamp;d->external=false;d->generation++;last_edit_ms=monotonic_ms();d->revision++;status("Reloaded from disk");}
static void session_init(void)
{
    const char *xdg = getenv("XDG_DATA_HOME");
    const char *home = getenv("HOME");
    int written;

    session_path[0] = 0;
    legacy_session_path[0] = 0;
    recovery_dir[0] = 0;
    if (home) {
        written = snprintf(legacy_session_path, sizeof legacy_session_path,
                           "%s/.folio-session", home);
        if (written < 0 || written >= PATH)
            legacy_session_path[0] = 0;
    }
    if (xdg && xdg[0] == '/') {
        written = snprintf(session_path, sizeof session_path,
                           "%s/folio/session", xdg);
        if (written < 0 || written >= PATH)
            session_path[0] = 0;
        written = snprintf(recovery_dir, sizeof recovery_dir,
                           "%s/folio/recovery", xdg);
        if (written < 0 || written >= PATH)
            recovery_dir[0] = 0;
    } else if (home) {
        written = snprintf(session_path, sizeof session_path,
                           "%s/.local/share/folio/session", home);
        if (written < 0 || written >= PATH)
            session_path[0] = 0;
        written = snprintf(recovery_dir, sizeof recovery_dir,
                           "%s/.local/share/folio/recovery", home);
        if (written < 0 || written >= PATH)
            recovery_dir[0] = 0;
    }
    if (!session_path[0] || !recovery_dir[0])
        session_save_disabled = true;
}

static unsigned long long session_hash_text(unsigned long long hash,
                                            const char *text)
{
    const unsigned char *p = (const unsigned char *)text;
    while (*p) {
        hash ^= *p++;
        hash *= 1099511628211ULL;
    }
    hash ^= 0xff;
    hash *= 1099511628211ULL;
    return hash;
}

static unsigned long long session_current_signature(void)
{
    unsigned long long hash = 1469598103934665603ULL;
    char number[64];

    hash = session_hash_text(hash, root);
    snprintf(number, sizeof number, "%d:%d", a.n,
             current() ? current()->id : 0);
    hash = session_hash_text(hash, number);
    for (int i = 0; i < a.n; i++) {
        Doc *d = &a.d[i];
        snprintf(number, sizeof number, "%d:%d:%d:%d:%lld:%lld:%lld",
                 d->id, d->mode, d->cursor, d->dirty ? 1 : 0,
                 (long long)d->stamp.st_dev, (long long)d->stamp.st_ino,
                 (long long)d->stamp.st_size);
        hash = session_hash_text(hash, number);
        hash = session_hash_text(hash, d->path);
        hash = session_hash_text(hash, d->name);
        if (d->dirty || !d->path[0])
            hash = session_hash_text(hash, d->code);
    }
    return hash;
}

static bool session_save(void)
{
    FolioSession session;
    unsigned long long signature;

    if (session_save_disabled || !session_path[0] || !recovery_dir[0])
        return false;
    memset(&session, 0, sizeof session);
    snprintf(session.root, sizeof session.root, "%s", root);
    session.active_id = current() ? current()->id : 0;
    session.count = a.n;
    for (int i = 0; i < a.n; i++) {
        Doc *d = &a.d[i];
        FolioSessionDoc *doc = &session.docs[i];
        doc->id = d->id;
        doc->mode = d->mode;
        doc->cursor = d->cursor;
        doc->dirty = d->dirty;
        doc->untitled = d->path[0] == '\0';
        doc->has_stamp = d->path[0] != '\0';
        doc->stamp_dev = (long long)d->stamp.st_dev;
        doc->stamp_ino = (long long)d->stamp.st_ino;
        doc->stamp_size = (long long)d->stamp.st_size;
        doc->stamp_mtime_sec = FOLIO_MTIME_SEC(d->stamp);
        doc->stamp_mtime_nsec = (long long)FOLIO_MTIME_NSEC(d->stamp);
        snprintf(doc->path, sizeof doc->path, "%s", d->path);
        snprintf(doc->name, sizeof doc->name, "%s", d->name);
        doc->text = (d->dirty || doc->untitled) ? d->code : NULL;
    }
    signature = session_current_signature();
    if (folio_session_save(session_path, recovery_dir, &session) != 0)
        return false;
    session_signature = signature;
    last_session_autosave_ms = monotonic_ms();
    return true;
}

static void session_autosave_tick(void)
{
    unsigned long long now = monotonic_ms();
    if (session_save_disabled || now - last_session_autosave_ms < 10000)
        return;
    last_session_autosave_ms = now;
    if (session_current_signature() == session_signature)
        return;
    if (!session_save())
        status("Could not save session recovery data");
}

static int session_try_load(FolioSession *session)
{
    int result;
    int saved;

    result = folio_session_load(session_path, recovery_dir, session);
    if (result == 0)
        return 0;
    saved = errno;
    if (saved == ENOENT && legacy_session_path[0] &&
        strcmp(legacy_session_path, session_path) != 0)
        return folio_session_load(legacy_session_path, recovery_dir, session);
    errno = saved;
    return -1;
}

static void session_load(void)
{
    FolioSession session;
    struct stat root_stat;
    int recovered = 0;
    int skipped = 0;

    if (!session_path[0] || !recovery_dir[0])
        return;
    if (session_try_load(&session) != 0) {
        if (errno != ENOENT) {
            session_save_disabled = true;
            status("Session recovery data is unreadable; not overwriting it");
        }
        return;
    }
    if (session.root[0] && stat(session.root, &root_stat) == 0 &&
        S_ISDIR(root_stat.st_mode))
        snprintf(root, sizeof root, "%s", session.root);

    for (int i = 0; i < session.count && a.n < MAX; i++) {
        FolioSessionDoc *saved = &session.docs[i];
        Doc *d;
        static char clean_text[CAP];
        struct stat stamp;
        bool external = false;

        if (saved->id > a.serial)
            a.serial = saved->id;
        if (!saved->untitled && !saved->dirty) {
            if (read_text_stamp(saved->path, clean_text, sizeof clean_text,
                                &stamp) != 0) {
                skipped++;
                continue;
            }
        } else if (!saved->untitled && saved->has_stamp) {
            memset(&stamp, 0, sizeof stamp);
            stamp.st_dev = (dev_t)saved->stamp_dev;
            stamp.st_ino = (ino_t)saved->stamp_ino;
            stamp.st_size = (off_t)saved->stamp_size;
            FOLIO_SET_MTIME(stamp, saved->stamp_mtime_sec, saved->stamp_mtime_nsec);
            {
                struct stat current_stat;
                if (stat(saved->path, &current_stat) != 0 ||
                    !same_file_stamp(&current_stat, &stamp))
                    external = true;
            }
        } else {
            memset(&stamp, 0, sizeof stamp);
        }

        d = &a.d[a.n];
        memset(d, 0, sizeof *d);
        d->code = malloc(CAP);
        if (!d->code) {
            skipped++;
            continue;
        }
        strcpy(d->code, saved->text ? saved->text : clean_text);
        snprintf(d->path, sizeof d->path, "%s", saved->path);
        snprintf(d->name, sizeof d->name, "%s",
                 saved->name[0] ? saved->name : base(saved->path));
        d->id = saved->id;
        d->mode = saved->mode;
        d->cursor = clamp(saved->cursor, 0, (int)strlen(d->code));
        d->dirty = saved->dirty;
        d->external = external;
        d->stamp = stamp;
        if (d->dirty || saved->untitled)
            recovered++;
        a.n++;
    }

    a.active = 0;
    for (int i = 0; i < a.n; i++) {
        if (a.d[i].id == session.active_id)
            a.active = i;
    }
    folio_session_free(&session);
    session_signature = session_current_signature();
    last_session_autosave_ms = monotonic_ms();
    if (recovered || skipped) {
        char message[160];
        snprintf(message, sizeof message,
                 "Session restored; %d recovered buffer(s)%s", recovered,
                 skipped ? ", some files skipped" : "");
        status(message);
    } else if (a.n) {
        status("Session restored");
    }
}

static void session_prepare(bool restore)
{
    FolioSession session;

    if (restore) {
        session_load();
        return;
    }
    if (!session_path[0] || !recovery_dir[0])
        return;
    if (session_try_load(&session) != 0) {
        if (errno != ENOENT)
            session_save_disabled = true;
        return;
    }
    for (int i = 0; i < session.count; i++) {
        if (session.docs[i].dirty || session.docs[i].untitled) {
            session_save_disabled = true;
            status("Previous recovered session preserved; start without arguments to restore it");
            break;
        }
    }
    folio_session_free(&session);
}

static bool ident(unsigned char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_';}
static void completion_add(const char*p,size_t n,const char*prefix,size_t k){if(n<=k||n>=80||strncmp(p,prefix,k)||completion_count>=64)return;for(int i=0;i<completion_count;i++)if(strlen(completions[i])==n&&!memcmp(completions[i],p,n))return;memcpy(completions[completion_count],p,n);completions[completion_count++][n]=0;}
static void complete_prepare(void){Doc*d=current();if(!d)return;size_t n=strlen(d->code),pos=(size_t)d->cursor;if(pos>n)pos=n;completion_start=pos;completion_end=pos;while(completion_start&&ident((unsigned char)d->code[completion_start-1]))completion_start--;while(completion_end<n&&ident((unsigned char)d->code[completion_end]))completion_end++;size_t k=pos-completion_start;completion_count=0;completion_id=d->id;const char*prefix=d->code+completion_start;
 for(int i=0;i<a.n&&completion_count<64;i++){const char*p=a.d[i].code;while(*p&&completion_count<64){if(!ident((unsigned char)*p)){p++;continue;}const char*q=p;while(ident((unsigned char)*p))p++;completion_add(q,(size_t)(p-q),prefix,k);}}
 static const char*kw[]={"return","while","for","if","else","struct","typedef","const","static","void","int","float","double","char","break","continue","switch","case","def","class","import","function","let","async","await","print","printf","include","public","private"};for(size_t i=0;i<sizeof kw/sizeof *kw;i++)completion_add(kw[i],strlen(kw[i]),prefix,k);complete_open=true;}
static void complete_apply(const char*w){Doc*d=current();if(!d||d->id!=completion_id)return;size_t n=strlen(d->code),k=strlen(w);if(completion_end>n||completion_start>completion_end||n-(completion_end-completion_start)+k>=CAP)return;snapshot(d);memmove(d->code+completion_start+k,d->code+completion_end,n-completion_end+1);memcpy(d->code+completion_start,w,k);d->dirty=true;d->generation++;last_edit_ms=monotonic_ms();d->revision++;d->cursor=(int)(completion_start+k);status("Completion inserted");}
static void split_toggle(void){if(split_open){split_open=false;return;}if(a.n<2){status("Open two files to split editor");return;}split_id=a.d[(a.active+1)%a.n].id;split_open=true;}
static void build_run(bool run){Doc*d=current();if(!d||!d->path[0]||d->dirty){status("Save the file before running");return;}if(job.pid){status("A command is running");return;}int m=mode(d);run_after_build=0;if(m==1||m==2){const char *ext=strrchr(d->path,'.');if(ext&&(!strcmp(ext,".h")||!strcmp(ext,".hpp"))){status("Open a source file, not a header");return;}if(!build_path[0]){char tmp[]="/tmp/folio-build-XXXXXX";int fd=mkstemp(tmp);if(fd<0){status("Cannot create build target");return;}close(fd);strcpy(build_path,tmp);}char *args[]={m==1?"cc":"c++","-Wall","-Wextra","-g",d->path,"-o",build_path,NULL};run_after_build=run;run_job(args,root);}else if(run){char *tool=m==3?"python3":m==5?NULL:m==4?"node":m==9?"sh":m==16?"lua":m==14?"php":m==15?"ruby":NULL;if(!tool){status("No runner configured; use Tasks");return;}char *args[]={tool,d->path,NULL};run_job(args,root);}else status("Build supported for C/C++; use Tasks for other languages");}
static void git_action(int action){char *status_args[]={"git","status","--short","--branch",NULL};char *diff_args[]={"git","--no-pager","diff","--no-ext-diff",NULL};char *log_args[]={"git","--no-pager","log","-n","15","--oneline",NULL};run_after_build=0;run_job(action==0?status_args:action==1?diff_args:log_args,root);}
static void custom_task(void){if(!command[0])return;char *args[]={"sh","-c",command,NULL};run_after_build=0;run_job(args,root);}
/* Workbench palette and compact canvas rows. */
static void apply_theme(cui_ctx *ui){
 cui_theme *t=cui_theme_get(ui);
 t->radius_control=FOLIO_UI_RADIUS_CONTROL;t->radius_panel=FOLIO_UI_RADIUS_PANEL;t->radius_surface=FOLIO_UI_RADIUS_SURFACE;
 t->control_sm=30;t->control_md=38;t->control_lg=46;t->text_body=ui_size;t->text_sm=ui_size-0.5f;t->text_xs=FOLIO_TYPE_CAPTION;t->text_lg=FOLIO_TYPE_TITLE;t->motion=reduced_motion?0:1;
#define T(k,x) t->colors[CUI_TOKEN_##k]=CUI_RGB(theme.c[x])
 T(SURFACE,TH_BG); t->colors[CUI_TOKEN_BACKGROUND]=CUI_RGB(theme.c[TH_BG]);T(SURFACE_MUTED,TH_SIDE);T(SURFACE_RAISED,TH_RAISED);
 T(FOREGROUND,TH_FG);T(TEXT_SECONDARY,TH_SECONDARY);T(TEXT_MUTED,TH_MUTED);
 T(BORDER,TH_BORDER);T(BORDER_SUBTLE,TH_BORDER);T(BORDER_STRONG,TH_BORDER);
 T(ACCENT,TH_ACCENT);T(ACCENT_STRONG,TH_ACCENT);T(ACCENT_SUBTLE,TH_ACTIVE);
 T(HOVER,TH_HOVER);T(ACTIVE,TH_ACTIVE);T(FOCUS_RING,TH_ACCENT);
#undef T
}
typedef struct {char title[320],tag[8]; int depth; bool selected, folder, expanded, dirty; unsigned color; float *hover;} FileRow;
static void paint_file(cui_ctx *ui,cui_rect r,void *user){FileRow *f=user;float x=r.x+10+f->depth*FOLIO_UI_EXPLORER_INDENT;
 /* Violet: the selected row is a rounded accent-tinted pill inset from the
  * sidebar edges (TH_ACTIVE, faint accent edge); hover is a softer wash. */
 cui_rect pill={r.x+6+f->depth*FOLIO_UI_EXPLORER_INDENT*0.5f,r.y+1,r.w-12-f->depth*FOLIO_UI_EXPLORER_INDENT*0.5f,r.h-2};
 if(f->selected)cui_draw_rect_border(ui,pill,CUI_CORNERS(FOLIO_UI_RADIUS_ROW),CUI_RGB(theme.c[TH_ACTIVE]),CUI_RGB(theme_mix(theme.c[TH_ACTIVE],theme.c[TH_ACCENT],0.25f)),1); else if(f->hover && *f->hover>0.01f){unsigned c=0; for(int k=0;k<24;k+=8){unsigned b=(theme.c[TH_SIDE]>>k)&255, h=(theme.c[TH_HOVER]>>k)&255;c|=((unsigned)(b+(float)((int)h-(int)b)*(*f->hover)))<<k;}cui_draw_rect(ui,pill,CUI_CORNERS(FOLIO_UI_RADIUS_ROW),CUI_RGB(c));}
 cui_push_clip(ui,r);
 if(f->folder){cui_draw_icon(ui,f->expanded?CUI_ICON_CHEVRON_DOWN:CUI_ICON_CHEVRON_RIGHT,(cui_rect){x-2,r.y+8,13,13},12,CUI_COLOR_TEXT_MUTED);cui_draw_icon(ui,f->expanded?CUI_ICON_FOLDER_OPEN:CUI_ICON_FOLDER,(cui_rect){x+14,r.y+6,17,17},16,CUI_RGB(theme.c[TH_SECONDARY]));}
 else if(!strcmp(f->tag,"TXT")||!strcmp(f->tag,"MD"))cui_draw_icon(ui,CUI_ICON_FILE_TEXT,(cui_rect){x+14,r.y+6,17,17},16,CUI_RGB(f->color));else cui_draw_text(ui,CUI_FONT_MEDIUM,11,(cui_vec2){x+14,r.y+8},CUI_RGB(f->color),f->tag,(int)strlen(f->tag));
 cui_draw_text(ui,CUI_FONT_BODY,(float)ui_size,(cui_vec2){x+38,r.y+6},CUI_COLOR_FOREGROUND,f->title,(int)strlen(f->title));
 if(f->dirty)cui_draw_circle(ui,(cui_vec2){r.x+r.w-10,r.y+15},3,CUI_COLOR_FOREGROUND);
 cui_pop_clip(ui);
}
/* Tag for a file without a hand-picked one: the extension (up to three
 * letters) when Folio knows the language, tinted from a small palette. */
static void file_tag_fallback(const char *name,char tag[8],unsigned *color){
 static const unsigned palette[]={0x519aba,0xe8c85b,0x56b6c2,0xb392f0,0xe37933,0x8dc149,0xd7ba7d,0xf55385};
 const char *e=strrchr(name,'.');int mode=syntax_detect_language(name,NULL);
 if(syntax_language_is_plain(mode)||!strcmp(syntax_language_id(mode),"generic"))return;
 const char *src=e&&e[1]?e+1:syntax_language_name(mode);size_t k=0;
 for(;src[k]&&k<3;k++)tag[k]=(char)toupper((unsigned char)src[k]);tag[k]=0;
 unsigned h=5381;for(const char *p=syntax_language_id(mode);*p;p++)h=h*33u+(unsigned char)*p;
 *color=palette[h%(sizeof palette/sizeof palette[0])];
}
static void file_tag(const char *name,bool folder,char tag[8],unsigned *color){struct{char tag[8];unsigned color;}F={"TXT",0x9da5b4},*fp=&F;
 const char *e=strrchr(name,'.');if(e){if(!strcasecmp(e,".c")){strcpy(fp->tag,"C");fp->color=0x519aba;}else if(!strcasecmp(e,".h")||!strcasecmp(e,".cpp")||!strcasecmp(e,".hpp")){strcpy(fp->tag,"C+");fp->color=0xb392f0;}else if(!strcasecmp(e,".py")){strcpy(fp->tag,"PY");fp->color=0x519aba;}else if(!strcasecmp(e,".js")||!strcasecmp(e,".jsx")){strcpy(fp->tag,"JS");fp->color=0xe8c85b;}else if(!strcasecmp(e,".ts")||!strcasecmp(e,".tsx")){strcpy(fp->tag,"TS");fp->color=0x519aba;}else if(!strcasecmp(e,".json")){strcpy(fp->tag,"{}");fp->color=0xd7ba7d;}else if(!strcasecmp(e,".html")){strcpy(fp->tag,"<>");fp->color=0xe37933;}else if(!strcasecmp(e,".css")){strcpy(fp->tag,"#");fp->color=0xb392f0;}else if(!strcasecmp(e,".rs")){strcpy(fp->tag,"RS");fp->color=0xe37933;}else if(!strcasecmp(e,".go")){strcpy(fp->tag,"GO");fp->color=0x56b6c2;}else if(!strcasecmp(e,".md")){strcpy(fp->tag,"MD");fp->color=0x519aba;}else if(!folder)file_tag_fallback(name,fp->tag,&fp->color);}else if(!folder)file_tag_fallback(name,fp->tag,&fp->color);
 const IconRule*rule=icon_theme_find(&file_icons,name);if(rule&&!folder){strcpy(fp->tag,rule->tag);fp->color=rule->color;}
 memcpy(tag,F.tag,8);*color=F.color;}
static bool file_row(cui_ctx *ui,const char *name,int depth,bool folder,bool expanded,bool selected,bool dirty){FileRow f={0};snprintf(f.title,sizeof f.title,"%s",name);f.depth=depth;f.folder=folder;f.expanded=expanded;f.selected=selected;f.dirty=dirty;f.color=0x9da5b4;strcpy(f.tag,"TXT");
 const char *e=strrchr(name,'.');if(e){if(!strcasecmp(e,".c")){strcpy(f.tag,"C");f.color=0x519aba;}else if(!strcasecmp(e,".h")||!strcasecmp(e,".cpp")||!strcasecmp(e,".hpp")){strcpy(f.tag,"C+");f.color=0xb392f0;}else if(!strcasecmp(e,".py")){strcpy(f.tag,"PY");f.color=0x519aba;}else if(!strcasecmp(e,".js")||!strcasecmp(e,".jsx")){strcpy(f.tag,"JS");f.color=0xe8c85b;}else if(!strcasecmp(e,".ts")||!strcasecmp(e,".tsx")){strcpy(f.tag,"TS");f.color=0x519aba;}else if(!strcasecmp(e,".json")){strcpy(f.tag,"{}");f.color=0xd7ba7d;}else if(!strcasecmp(e,".html")){strcpy(f.tag,"<>");f.color=0xe37933;}else if(!strcasecmp(e,".css")){strcpy(f.tag,"#");f.color=0xb392f0;}else if(!strcasecmp(e,".rs")){strcpy(f.tag,"RS");f.color=0xe37933;}else if(!strcasecmp(e,".go")){strcpy(f.tag,"GO");f.color=0x56b6c2;}else if(!strcasecmp(e,".md")){strcpy(f.tag,"MD");f.color=0x519aba;}else if(!folder)file_tag_fallback(name,f.tag,&f.color);}else if(!folder)file_tag_fallback(name,f.tag,&f.color);
 const IconRule*rule=icon_theme_find(&file_icons,name);if(rule&&!folder){strcpy(f.tag,rule->tag);f.color=rule->color;}
 f.hover=cui_state(ui,cui_make_id(ui,"file-hover-value"),sizeof(float));cui_canvas_opts o={.focusable=true};cui_canvas_result r=cui_canvas_ex(ui,"row",CUI_FILL,CUI_PX(FOLIO_UI_EXPLORER_ROW_HEIGHT),paint_file,&f,sizeof f,&o);*f.hover=cui_animate(ui,cui_make_id(ui,"file-hover-animation"),r.hovered?1.0f:0.0f);return r.clicked;
}
typedef struct {Doc *doc;int caret,total,first,rows;} Mini;
/* Lines in view in the active editor (1-based first line), for the minimap. */
static int view_first=1,view_rows=0;
static void paint_map(cui_ctx *ui,cui_rect r,void *user){Mini *m=user;const char *p=m->doc->code;float dy=r.h/(m->total?m->total:1);if(dy>4)dy=4;if(dy<1)dy=1;int n=(int)(r.h/dy);int stride=(m->total+n-1)/(n?n:1);if(stride<1)stride=1;int line=0;while(*p&&line<n*stride){int col=0;bool comment=false;const char *q=p;while(*q==' '||*q=='\t')q++;comment=q[0]=='/'&&q[1]=='/';while(*p&&*p!='\n'){col++;p++;}if(line%stride==0){float y=r.y+(line/stride)*dy;float w=col*0.9f;if(w>r.w-8)w=r.w-8;if(w>0){/* Violet: marks take a hint of the line's leading token colour. */uint32_t mc=comment?theme.syntax[SYN_COMMENT]:*q=='#'||*q=='@'?theme.syntax[SYN_PREPROCESSOR]:*q=='"'||*q=='\''?theme.syntax[SYN_STRING]:(*q=='}'||*q=='{'||*q==')')?theme.c[TH_MUTED]:(!strncmp(q,"static",6)||!strncmp(q,"return",6)||!strncmp(q,"if",2)||!strncmp(q,"for",3)||!strncmp(q,"const",5)||!strncmp(q,"import",6)||!strncmp(q,"class",5))?theme.syntax[SYN_KEYWORD]:theme.c[TH_SECONDARY];cui_draw_rect(ui,(cui_rect){r.x+6,y,w,dy>2?2:1},CUI_CORNERS(1),cui_alpha(CUI_RGB(mc),comment?0.55f:0.45f));}}if(*p)p++;line++;}
 /* Violet: the visible range is a translucent accent band with a faint
  * edge (FOLIO_ALPHA_MINIMAP_VIEW); without a known range, a caret mark. */
 if(m->rows>0){float y0=r.y+((m->first-1)/stride)*dy,h=((m->rows+stride-1)/stride)*dy;if(h<8)h=8;if(y0+h>r.y+r.h)y0=r.y+r.h-h;if(y0<r.y)y0=r.y;
  cui_draw_rect_border(ui,(cui_rect){r.x+2,y0,r.w-4,h},CUI_CORNERS(4),cui_alpha(CUI_RGB(theme.c[TH_ACCENT]),FOLIO_ALPHA_MINIMAP_VIEW),cui_alpha(CUI_RGB(theme.c[TH_ACCENT]),FOLIO_ALPHA_MINIMAP_VIEW*2.5f),1);}
 else{float y=r.y+((m->caret-1)/stride)*dy; cui_draw_rect(ui,(cui_rect){r.x,y,r.w,3},CUI_CORNERS(0),CUI_RGB(theme.c[TH_ACCENT]));}}
static void preview_map(cui_ctx*ui,Doc*d,int caret,int total){Mini m={d,caret,total,view_first,view_rows};cui_canvas_result r=cui_canvas(ui,"minimap",CUI_PX(FOLIO_UI_MINIMAP_WIDTH),CUI_FILL,paint_map,&m,sizeof m);if(r.clicked&&r.rect.h>0){float dy=r.rect.h/(total?total:1);if(dy>4)dy=4;if(dy<1)dy=1;int n=(int)(r.rect.h/dy);int stride=(total+n-1)/(n?n:1);if(stride<1)stride=1;goto_line=(int)(r.mouse.y/dy)*stride+1;if(goto_line>total)goto_line=total;}}
static void output(cui_ctx*ui){if(interactive_terminal){cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.gap=2){cui_row(ui,.gap=4){if(cui_button(ui,"Task output",.icon=CUI_ICON_TERMINAL,.size=CUI_SIZE_SM))interactive_terminal=false;if(cui_button(ui,"Hide",.icon=CUI_ICON_X,.size=CUI_SIZE_SM))output_panel=false;}terminal_ui_draw(ui,root,terminal_size);}return;}cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.gap=1,.pad=3){cui_row(ui,.gap=4){cui_text(ui,"Terminal",.font=CUI_FONT_MEDIUM,.size=13);if(cui_button(ui,"Problems",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST))problems_open=true;if(cui_button(ui,"Interactive PTY",.icon=CUI_ICON_TERMINAL,.size=CUI_SIZE_SM)&&terminal_ui_available()){interactive_terminal=true;}cui_spacer(ui);if(job.pid){if(cui_button(ui,"Stop",.icon=CUI_ICON_SQUARE,.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST))job_stop(&job);}else cui_textf(ui,"Exit: %d",job.exit_code);if(cui_button(ui,"Clear",.icon=CUI_ICON_TRASH_2,.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST)){cui_terminal_clear(&console);console_seen=job.len;}if(cui_button(ui,"Hide",.icon=CUI_ICON_X,.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST))output_panel=false;}cui_terminal_result r=cui_terminal(ui,"console",&console,.height=-1,.size=terminal_size,.prompt="$ ",.no_input=job.pid>0);if(r.interrupt)job_stop(&job);if(r.command&&*r.command&&!job.pid){char *args[]={"sh","-c",(char*)r.command,NULL};run_after_build=0;run_job(args,root);}}}
/* Search sidebar: the active file on top, the whole workspace below. */
static void search_section_label(cui_ctx *ui,const char *icon,const char *text){
 cui_row(ui,.pad_x=4,.pad_top=6,.gap=6,.align=CUI_ALIGN_CENTER){
  cui_text(ui,icon,.font=CUI_FONT_ICONS,.size=12,.color=CUI_COLOR_TEXT_MUTED);
  cui_text(ui,text,.size=FOLIO_TYPE_CAPTION,.font=CUI_FONT_MEDIUM,.color=CUI_COLOR_TEXT_SECONDARY,.nowrap=true);
 }
}
static void search_panel_ui(cui_ctx *ui){
 Doc *d=current();
 search_section_label(ui,CUI_ICON_FILE_TEXT,d?d->name:"No file open");
 cui_row(ui,.gap=6,.align=CUI_ALIGN_CENTER){
  bool go=(cui_search(ui,"search",search,sizeof search,.placeholder="Find in file",.width=CUI_FILL)&CUI_SUBMITTED)!=0;
  if(cui_icon_button(ui,CUI_ICON_ARROW_DOWN,.tooltip="Find next (Enter)",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_SECONDARY,.disabled=!d||!search[0])||go)find_pending=d!=NULL&&search[0];
  if(cui_icon_button(ui,CUI_ICON_PENCIL,.tooltip="Replace",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST,.disabled=!d))replace_open=true;
 }
 cui_gap(ui,4);cui_separator(ui);
 search_section_label(ui,CUI_ICON_FOLDER,base(root));
 int running=0,truncated=0;size_t hits=ws_snapshot(&workspace_search,workspace_hits,WS_LIMIT,&running,&truncated);
 cui_row(ui,.gap=6,.align=CUI_ALIGN_CENTER){
  bool go=(cui_search(ui,"workspace-query",workspace_query,sizeof workspace_query,.placeholder="Search all files",.width=CUI_FILL)&CUI_SUBMITTED)!=0;
  bool cs=workspace_case;
  if(cui_button(ui,"Aa",.size=CUI_SIZE_SM,.variant=cs?CUI_BUTTON_SECONDARY:CUI_BUTTON_GHOST,.selected=cs,.tooltip=cs?"Match case: on":"Match case: off"))workspace_case=!workspace_case;
  if(running){if(cui_icon_button(ui,CUI_ICON_X,.tooltip="Stop search",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST))ws_cancel(&workspace_search);}
  else if((cui_icon_button(ui,CUI_ICON_SEARCH,.tooltip="Search workspace (Enter)",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_PRIMARY,.disabled=!workspace_query[0])||go)&&workspace_query[0]){if(ws_start(&workspace_search,root,workspace_query,workspace_case))status("Cannot start search");}
 }
 cui_row(ui,.pad_x=4,.gap=6,.align=CUI_ALIGN_CENTER){
  if(running)cui_spinner(ui,12);
  char summary[96];snprintf(summary,sizeof summary,"%zu result%s%s",hits,hits==1?"":"s",truncated?" (limit reached)":running?"  searching":"");
  cui_text(ui,summary,.size=FOLIO_TYPE_CAPTION,.color=CUI_COLOR_TEXT_MUTED,.nowrap=true);
 }
 if(!hits&&!running){
  cui_column(ui,.width=CUI_FILL,.pad_y=24){cui_empty_state(ui,workspace_query[0]?"No matches":"Search the workspace",.icon=CUI_ICON_SEARCH,.description=workspace_query[0]?"Check the spelling or turn off Match case.":"Type a word and press Enter. Large and binary files are skipped.");}
  return;
 }
 cui_scroll(ui,.id="workspace-matches",.gap=1){
  for(size_t i=0;i<hits;i++){
   WsHit*h=&workspace_hits[i];char title[160],line[260],trail[16];
   const char *t=h->text;while(*t==' '||*t=='\t')t++;
   snprintf(title,sizeof title,"%.150s",base(h->path));snprintf(line,sizeof line,"%.250s",t);snprintf(trail,sizeof trail,"%u",h->line);
   cui_push_id_int(ui,(int)i);
   if(cui_list_item(ui,line,.icon=CUI_ICON_FILE_TEXT,.subtitle=title,.trailing=trail)){load(h->path);char *resolved=realpath(h->path,NULL);if(resolved&&current()&&!strcmp(current()->path,resolved))goto_line=(int)h->line;free(resolved);}
   cui_pop_id(ui);
  }
 }
}
static void explorer(cui_ctx*ui){
 if(ext_panel){extensions_sidebar(ui);return;}
 cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.bg=CUI_COLOR_SURFACE_MUTED,.pad=responsive_tiny()?6:10,.gap=6,){
 cui_row(ui,.pad_x=responsive_tiny()?2:6,.pad_y=4,.gap=2){
 cui_text(ui,search_panel?"Search":"Explorer",.size=FOLIO_TYPE_TITLE+1,.font=CUI_FONT_MEDIUM,.width=CUI_FILL,.nowrap=true);if(!search_panel){cui_push_id(ui,"root-context");fs_menu(ui,root,true,true);cui_pop_id(ui);}
 if(!search_panel){
 if(cui_icon_button(ui,CUI_ICON_PLUS,.tooltip="New file",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST))fs_begin(0,root);
 if(cui_icon_button(ui,CUI_ICON_FOLDER,.tooltip="New folder",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST))fs_begin(1,root);
 /* Violet: three header actions as in the mockup (new file, new folder,
  * more); Open workspace and Refresh live in the more menu. */
 cui_menu(ui,"More actions",.icon=CUI_ICON_ELLIPSIS,.icon_only=true,.variant=CUI_BUTTON_GHOST){if(cui_menu_item(ui,"Open workspace",.icon=CUI_ICON_FOLDER_OPEN))folder_picker=true;if(cui_menu_item(ui,"Refresh",.icon=CUI_ICON_REFRESH_CW))cached_root[0]=0;if(cui_menu_item(ui,"Filter files",.icon=CUI_ICON_SEARCH,.checked=show_filter))show_filter=!show_filter;if(cui_menu_item(ui,"Open editors",.icon=CUI_ICON_LIST,.checked=show_open_editors))show_open_editors=!show_open_editors;if(cui_menu_item(ui,"Parent folder",.icon=CUI_ICON_ARROW_UP)){char*slash=strrchr(root,'/');if(slash&&slash!=root)*slash=0;else if(slash)root[1]=0;}}
 }
 }
 if(search_panel)search_panel_ui(ui);
 else {
 if(show_open_editors){cui_text(ui,"OPEN EDITORS",.size=11,.font=CUI_FONT_MEDIUM);for(int i=0;i<a.n;i++){Doc*d=&a.d[i];cui_push_id_int(ui,d->id);if(file_row(ui,d->name,0,false,false,i==a.active,d->dirty))a.active=i;cui_pop_id(ui);}}
 if(show_filter)cui_search(ui,"filter",filter,sizeof filter,.placeholder="Filter files",.size=CUI_SIZE_SM);
 if(strcmp(root,cached_root))scan_folder();
 cui_row(ui,.pad_x=8,.pad_y=4,.gap=8,.align=CUI_ALIGN_CENTER){cui_icon(ui,CUI_ICON_CHEVRON_DOWN,13,CUI_COLOR_TEXT_SECONDARY);cui_icon(ui,CUI_ICON_FOLDER_OPEN,16,CUI_COLOR_TEXT_SECONDARY);cui_text(ui,base(root),.size=(float)ui_size+1,.font=CUI_FONT_MEDIUM,.color=CUI_COLOR_FOREGROUND,.nowrap=true,.width=CUI_FILL);}
 cui_scroll(ui,.id="workspace",.gap=1){for(int i=0;i<entry_count;i++){Entry*e=&entries[i];if(show_filter&&filter[0]&&!e->folder&&!strstr(e->name,filter))continue;cui_push_id(ui,e->path);bool click=file_row(ui,e->name,e->depth,e->folder,is_expanded(e->path),current()&&!strcmp(current()->path,e->path),false);fs_menu(ui,e->path,e->folder,false);cui_pop_id(ui);if(click){if(e->folder){toggle_folder(e->path);break;}else load(e->path);}}}
 }
 }}
static int mark_cmp(const void*a,const void*b){const cui_text_mark*x=a,*y=b;return (x->start>y->start)-(x->start<y->start);}
static cui_text_mark *doc_marks(Doc*d,int *count){static cui_text_mark marks[128];static unsigned long long hash;static unsigned long gen;static int id,version,n;*count=0;if(!lsp_enabled||synced_id!=d->id||d->lsp_generation!=d->generation||!server.ready)return NULL;unsigned long long h=1469598103934665603ULL;for(int i=0;i<server.count;i++){Diagnostic*x=&server.diag[i];h=(h^(unsigned)x->line)*1099511628211ULL;h=(h^(unsigned)x->col)*1099511628211ULL;h=(h^(unsigned)x->end_line)*1099511628211ULL;h=(h^(unsigned)x->end_col)*1099511628211ULL;h=(h^(unsigned)x->severity)*1099511628211ULL;}if(id==d->id&&version==server.version&&gen==d->generation&&hash==h){*count=n;return marks;}id=d->id;version=server.version;gen=d->generation;hash=h;n=0;size_t len=strlen(d->code);for(int i=0;i<server.count;i++){Diagnostic*x=&server.diag[i];size_t lo,hi;if(lsp_offset(d->code,x->line,x->col,&lo)||lsp_offset(d->code,x->end_line,x->end_col,&hi))continue;if(hi<=lo&&lo<len)hi=lo+1;if(hi>lo&&hi<=len)marks[n++]=(cui_text_mark){(int)lo,(int)hi,x->severity==1?3:2};}qsort(marks,n,sizeof marks[0],mark_cmp);*count=n;return marks;}
static bool capture_input(cui_ctx*ui,const cui_input_event*e,void*u){return terminal_ui_capture(ui,e,u)||advanced_ui_capture(ui,e,u);}
static void advanced_sync(void) {
    for (int i = 0; i < MAX; i++) {
        AdvView *v = adv_views[i];
        Doc *d = NULL;
        if (!v)
            continue;
        for (int j = 0; j < a.n; j++)
            if (a.d[j].id == v->doc_id)
                d = &a.d[j];
        if (!d) {
            adv_free(&v->model);
            free(v);
            adv_views[i] = NULL;
            continue;
        }
        if (v->seen_generation != v->model.generation &&
            d->generation != v->source_generation) {
            /* Another edit path changed the document while the advanced
             * model had unsynced text. Preserve that text in the existing
             * bulk-edit snapshot instead of silently discarding it when the
             * advanced view is recreated. */
            memcpy(edit_backup, v->model.text, strlen(v->model.text) + 1);
            backup_id = d->id;
            backup_dirty = true;
            v->seen_generation = v->model.generation;
            v->source_generation = d->generation + 1;
            status("Advanced edits conflicted; saved to bulk-edit snapshot");
            continue;
        }
        if (v->seen_generation != v->model.generation &&
            d->generation == v->source_generation) {
            strcpy(d->code, v->model.text);
            d->dirty = true;
            d->generation++;
            v->source_generation = d->generation;
            v->seen_generation = v->model.generation;
            last_edit_ms = monotonic_ms();
            if (backup_id == d->id)
                backup_id = 0;
        }
        if (doc_uses_advanced(d) && d->generation == v->source_generation)
            d->cursor = (int)v->model.cursors[0].pos;
    }
}
static AdvView *advanced_get(Doc*d){int slot=-1;for(int i=0;i<MAX;i++){if(adv_views[i]&&adv_views[i]->doc_id==d->id){slot=i;break;}if(!adv_views[i]&&slot<0)slot=i;}if(slot<0)return NULL;AdvView*v=adv_views[slot];if(v&&(v->doc_id!=d->id||v->source_generation!=d->generation||v->model.mode!=mode(d))){adv_free(&v->model);free(v);adv_views[slot]=v=NULL;}if(!v){v=calloc(1,sizeof *v);if(!v)return NULL;if(adv_init(&v->model,d->code,CAP,mode(d))){free(v);return NULL;}v->doc_id=d->id;v->source_generation=d->generation;v->tabs=indent;adv_caret(&v->model,(size_t)clamp(d->cursor,0,(int)v->model.len),0,0);v->follow=true;adv_views[slot]=v;}return v;}
static void advanced_free_closed(void){for(int i=0;i<MAX;i++){AdvView*v=adv_views[i];if(!v)continue;bool open=false;for(int k=0;k<a.n;k++)if(a.d[k].id==v->doc_id)open=true;if(!open){adv_free(&v->model);free(v);adv_views[i]=NULL;}}}
static void advanced_cleanup(void){for(int i=0;i<MAX;i++)if(adv_views[i]){adv_free(&adv_views[i]->model);free(adv_views[i]);adv_views[i]=NULL;}}
static bool ensure_directory(const char *directory){
    char path[PATH];size_t n=strlen(directory);
    if(!n||n>=sizeof path)return false;
    memcpy(path,directory,n+1);
    for(size_t i=1;i<=n;i++){
        if(path[i]=='/'||path[i]==0){
            char saved=path[i];path[i]=0;
            if(mkdir(path,0755)&&errno!=EEXIST)return false;
            path[i]=saved;
        }
    }
    return true;
}
static void reload_custom_languages(bool announce){
    char directory[PATH];int invalid=0,loaded;
    if(syntax_custom_language_directory(directory,sizeof directory)){
        if(announce)status("Could not resolve custom language directory");
        return;
    }
    loaded=syntax_load_custom_languages(directory,&invalid);
    advanced_cleanup();
    for(int i=0;i<a.n;i++)a.d[i].lsp_epoch=0;
    if(loaded<0)status("Could not read custom language directory");
    else if(invalid){
        char message[160];
        snprintf(message,sizeof message,"Loaded %d custom language%s; %d invalid file%s skipped",
                 loaded,loaded==1?"":"s",invalid,invalid==1?"":"s");
        status(message);
    }else if(announce){
        char message[160];
        snprintf(message,sizeof message,"Loaded %d custom language%s",
                 loaded,loaded==1?"":"s");
        status(message);
    }
}
static void create_custom_language(void){
    static const char *template_text=
        "{\n"
        "  \"name\": \"My Language\",\n"
        "  \"id\": \"my-language\",\n"
        "  \"extensions\": [\"mylang\"],\n"
        "  \"filenames\": [],\n"
        "  \"keywords\": [\"fn\", \"let\", \"if\", \"else\", \"return\"],\n"
        "  \"types\": [\"Int\", \"String\", \"Bool\"],\n"
        "  \"constants\": [\"true\", \"false\", \"null\"],\n"
        "  \"lineComments\": [\"//\"],\n"
        "  \"blockComments\": [[\"/*\", \"*/\"]],\n"
        "  \"strings\": [[\"\\\"\", \"\\\"\"], [\"'\", \"'\"]],\n"
        "  \"annotations\": true,\n"
        "  \"variables\": true\n"
        "}\n";
    char directory[PATH],path[PATH];
    if(syntax_custom_language_directory(directory,sizeof directory)||
       !ensure_directory(directory)){
        status("Could not create custom language directory");
        return;
    }
    if(snprintf(path,sizeof path,"%s/custom-language.json",directory)>=(int)sizeof path){
        status("Custom language path is too long");
        return;
    }
    if(access(path,F_OK)&&atomic_save(path,template_text)){
        status("Could not create custom language template");
        return;
    }
    reload_custom_languages(false);
    settings_open=false;
    load(path);
    status("Edit the custom language, save, then Language > Reload custom languages");
}
static void import_custom_language(const char *path){
    char error[112],directory[PATH],destination[PATH];
    char *text=NULL;FILE *file;long size;
    if(syntax_validate_custom_language(path,error,sizeof error)){
        char message[160];
        snprintf(message,sizeof message,"Invalid custom language: %.112s",error);
        status(message);
        return;
    }
    if(syntax_custom_language_directory(directory,sizeof directory)||
       !ensure_directory(directory)){
        status("Could not create custom language directory");
        return;
    }
    if(snprintf(destination,sizeof destination,"%s/%s",directory,base(path))>=(int)sizeof destination){
        status("Custom language path is too long");
        return;
    }
    if(strcmp(path,destination)){
        file=fopen(path,"rb");
        if(!file||fseek(file,0,SEEK_END)||(size=ftell(file))<0||size>262144||
           fseek(file,0,SEEK_SET)){
            if(file)fclose(file);
            status("Could not read custom language file");
            return;
        }
        text=malloc((size_t)size+1);
        if(!text||fread(text,1,(size_t)size,file)!=(size_t)size){
            free(text);fclose(file);
            status("Could not read custom language file");
            return;
        }
        fclose(file);text[size]=0;
        if(atomic_save(destination,text)){
            free(text);
            status("Could not install custom language file");
            return;
        }
        free(text);
    }
    reload_custom_languages(true);
}

/* "Ask Folio AI": a compact prompt floating over the editor's bottom-right
 * corner while the agent panel is closed. Sending opens the panel and starts
 * the task with the active file as context. */
static bool ask_hidden;static char ask_text[1024];
static void agent_toggle(void);
/* Accent glow under the floating Ask Folio AI card (painted once per frame
 * as one shadow quad; no blur pass, no texture). */
static void paint_ask_glow(cui_ctx*ui,cui_rect r,void*u){(void)u;cui_rect c={r.x+14,r.y+14,r.w-28,r.h-28};
 cui_draw_shadow(ui,c,CUI_CORNERS(FOLIO_UI_RADIUS_FLOATING),14,0,(cui_vec2){0,3},cui_alpha(CUI_RGB(theme.c[TH_ACCENT]),FOLIO_ALPHA_GLOW));}
static void ask_box(cui_ctx*ui){
 if(agent_open||ask_hidden||perf_focus||responsive_narrow())return;
 /* Violet: accent-edged floating card with a soft accent glow; sparkle
  * title, subtitle, expand/close; model chip, prompt, @ mention, violet
  * send. No attach button: Folio has no attachment flow to back it. */
 /* The stack's 14px pad gives the glow room inside its own clip; the outer
  * pads shrink by the same amount so the card keeps its place. */
 cui_column(ui,.pad_right=(minimap?FOLIO_UI_MINIMAP_WIDTH+FOLIO_UI_AI_RIGHT_OFFSET:FOLIO_UI_AI_RIGHT_OFFSET)-14,.pad_bottom=FOLIO_UI_AI_ABOVE_STATUS-14){
 cui_box(ui,.dir=CUI_STACK,.pad=14){
 cui_canvas(ui,"ask-glow",CUI_FILL,CUI_FILL,paint_ask_glow,NULL,0);
 cui_column(ui,.width=CUI_PX(responsive_compact()?380:FOLIO_UI_AI_WIDTH-25),.pad=14,.gap=12,.radius=FOLIO_UI_RADIUS_FLOATING,.border=1,.border_color=CUI_RGB(theme_mix(theme.c[TH_BORDER],theme.c[TH_ACCENT],FOLIO_TINT_CARD_BORDER)),.bg=CUI_RGB(theme_tint(&theme,TH_RAISED,0.05f)),.elevation=CUI_ELEVATION_FLOATING){
  cui_row(ui,.width=CUI_FILL,.gap=12,.align=CUI_ALIGN_CENTER){cui_icon(ui,CUI_ICON_SPARKLES,22,CUI_COLOR_ACCENT);
   cui_column(ui,.gap=2,.width=CUI_FILL){cui_text(ui,"Ask Folio AI",.font=CUI_FONT_MEDIUM,.size=15,.nowrap=true);cui_text(ui,"Explain, refactor, generate, or debug code\xe2\x80\xa6",.size=12.5f,.color=CUI_COLOR_TEXT_SECONDARY,.nowrap=true);}
   if(cui_icon_button(ui,CUI_ICON_MAXIMIZE_2,.tooltip="Open the agent panel",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST))agent_toggle();
   if(cui_icon_button(ui,CUI_ICON_X,.tooltip="Hide (the header panel button brings it back)",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST))ask_hidden=true;}
  cui_row(ui,.width=CUI_FILL,.gap=6,.align=CUI_ALIGN_CENTER){
   char model[48];snprintf(model,sizeof model,"%.40s",agent.config.model[0]?agent.config.model:"Choose model");
   if(cui_button(ui,model,.icon_right=CUI_ICON_CHEVRON_DOWN,.size=CUI_SIZE_SM,.variant=CUI_BUTTON_SECONDARY,.tooltip="Provider and model settings"))agent_settings_open=true;
   int r=cui_input(ui,"ask-input",ask_text,sizeof ask_text,.placeholder="Ask about this file\xe2\x80\xa6",.size=CUI_SIZE_SM,.width=CUI_FILL);
   if(cui_icon_button(ui,CUI_ICON_AT_SIGN,.tooltip="Mention the active file",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST)){Doc*d=current();if(d&&d->path[0]){size_t n=strlen(ask_text);snprintf(ask_text+n,sizeof ask_text-n,"%s@%s ",n?" ":"",base(d->path));}}
   bool send=cui_icon_button(ui,CUI_ICON_SEND,.tooltip="Send to Folio Agent",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_PRIMARY,.disabled=!ask_text[0]);
   if((send||(r&CUI_SUBMITTED))&&ask_text[0]){agent_open=true;agent_send(&agent,ask_text);ask_text[0]=0;}}
 }}}
}
static void go_home(void);
static void editor(cui_ctx*ui,int*line,int*col){
 int total=1;
 cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.gap=0,.bg=CUI_COLOR_SURFACE,){
 {static int seen_active=-2;if(seen_active!=-2&&a.active!=seen_active)ext_editor_active=false;seen_active=a.active;}
 if(a.n||ext_editor_open){cui_row(ui,.width=CUI_FILL,.gap=0,.bg=CUI_RGB(theme.c[TH_SIDE])){
  /* Violet tab strip (docs/UI-VIOLET-2.7.md): file-type tag, name, close.
   * The active tab is an accent-tinted rounded tab with a 2px accent
   * underline; inactive tabs are transparent with secondary text and a thin
   * divider. Previous/next tab stay on Ctrl+Tab / Ctrl+Shift+Tab and the
   * All tabs menu; Explorer is one click away on the rail. */
  cui_scroll(ui,.id="editor-tabs",.horizontal=true,.width=CUI_FILL,.height=CUI_PX(responsive_compact()?38:FOLIO_UI_TAB_HEIGHT)){
   cui_row(ui,.pad_x=6,.pad_top=4,.gap=2,.align=CUI_ALIGN_END){
    for(int i=0;i<a.n;i++){bool on=i==a.active&&!(ext_editor_open&&ext_editor_active);char label[96];snprintf(label,sizeof label,"%.*s%s##tab%d",responsive_tiny()?24:48,a.d[i].name,a.d[i].dirty?" \u2022":"",a.d[i].id);
     char ttag[8];unsigned tcol;file_tag(a.d[i].name,false,ttag,&tcol);
     if(i>0&&!on&&i-1!=a.active)cui_column(ui,.pad_y=12){cui_box(ui,.width=CUI_PX(1),.height=CUI_PX(16),.bg=CUI_RGB(theme.c[TH_BORDER])){}}
     cui_column(ui,.gap=0,.radius=FOLIO_UI_RADIUS_CONTROL,.bg=on?CUI_RGB(theme_tint(&theme,TH_BG,FOLIO_TINT_TAB_ACTIVE)):cui_alpha(CUI_RGB(0),0)){
      cui_row(ui,.gap=2,.pad_left=12,.pad_right=4,.pad_top=2,.align=CUI_ALIGN_CENTER){cui_text(ui,ttag,.font=CUI_FONT_MEDIUM,.size=11,.color=CUI_RGB(tcol),.nowrap=true);if(cui_button(ui,label,.variant=CUI_BUTTON_GHOST,.size=CUI_SIZE_SM,.color=on?CUI_COLOR_FOREGROUND:CUI_COLOR_TEXT_SECONDARY,.tooltip=a.d[i].path)){a.active=i;ext_editor_active=false;}
       char close_id[32];snprintf(close_id,sizeof close_id,"close##%d",a.d[i].id);
       cui_push_id(ui,close_id);if(cui_icon_button(ui,CUI_ICON_X,.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST,.tooltip="Close tab")){a.active=i;request_close();}cui_pop_id(ui);}
      cui_box(ui,.width=CUI_FILL,.height=CUI_PX(FOLIO_UI_TAB_UNDERLINE),.radius=1,.bg=on?CUI_RGB(theme.c[TH_ACCENT]):cui_alpha(CUI_RGB(0),0)){}
     }}
    ext_editor_tab_strip(ui);
   }
  }
  if(a.n>1)cui_menu(ui,"All tabs",.icon=CUI_ICON_LIST,.variant=CUI_BUTTON_GHOST,.icon_only=true){
   for(int i=0;i<a.n;i++){cui_push_id_int(ui,a.d[i].id);if(cui_menu_item(ui,a.d[i].name,.checked=i==a.active&&!ext_editor_active)){a.active=i;ext_editor_active=false;}cui_pop_id(ui);}
  }
  cui_row(ui,.pad_x=8,.gap=2){
   if(cui_icon_button(ui,CUI_ICON_PANEL_LEFT,.tooltip="Split editor",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST,.selected=split_open))split_toggle();
   if(cui_icon_button(ui,CUI_ICON_PLAY,.tooltip="Run current file",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST)){output_panel=true;build_run(true);}
  }
 }}
 Doc*d=ext_editor_open&&ext_editor_active?NULL:current();if(ext_editor_open&&ext_editor_active)ext_editor(ui);else if(d){
 cui_box(ui,.dir=CUI_STACK,.width=CUI_FILL,.height=CUI_FILL,.align=CUI_ALIGN_END,.justify=CUI_JUSTIFY_END){
 cui_row(ui,.width=CUI_FILL,.height=CUI_FILL,.gap=0,.pad_left=4){cui_column(ui,.width=CUI_FILL,.height=CUI_FILL){cui_push_id_int(ui,d->id);cui_push_id_int(ui,d->revision);AdvView*v=doc_uses_advanced(d)?advanced_get(d):NULL;if(v)v->read_only=doc_read_only(d);if(v){if(select_pending){adv_select_next(&v->model);select_pending=false;}if(goto_line>0){advanced_ui_goto(v,(size_t)(goto_line-1),0);goto_line=0;}if(find_pending){advanced_ui_find(v,search);find_pending=false;}int count=0;cui_text_mark*marks=doc_marks(d,&count);advanced_ui_draw(ui,v,font_size,indent,theme.syntax,marks,count,semantic_spans,(semantic_enabled&&semantic_doc==d->id&&semantic_generation==d->generation&&semantic_epoch==d->lsp_epoch)?semantic_count:0);d->cursor=(int)v->model.cursors[0].pos;editor_selection_doc=d->id;editor_selection_start=v->model.cursors[0].anchor<v->model.cursors[0].pos?v->model.cursors[0].anchor:v->model.cursors[0].pos;editor_selection_end=v->model.cursors[0].anchor>v->model.cursors[0].pos?v->model.cursors[0].anchor:v->model.cursors[0].pos;editor_selection_generation=d->generation;*line=(int)adv_line(&v->model,v->model.cursors[0].pos)+1;*col=(int)adv_column(&v->model,v->model.cursors[0].pos,indent)+1;total=(int)v->model.line_count;view_first=(int)v->first+1;view_rows=v->rows;}else{if(select_pending){size_t lo,hi;if(edit_word(d->code,(size_t)d->cursor,&lo,&hi))cui_code_editor_select(ui,"editor",(int)lo,(int)hi);select_pending=false;}if(goto_line>0){cui_code_editor_goto(ui,"editor",goto_line,1);goto_line=0;}if(find_pending){cui_code_editor_find(ui,"editor",search);find_pending=false;}double editor_start=perf_profile?perf_now():0; int mark_count=0;cui_text_mark*marks=doc_marks(d,&mark_count);cui_code_editor_result r=cui_code_editor(ui,"editor",d->code,CAP,.lang=lang(d),.height=-1,.tab_size=indent,.size=font_size,.marks=marks,.mark_count=mark_count,.read_only=doc_read_only(d));if(perf_profile)perf_editor_ms+=perf_now()-editor_start;if(r.changed){last_edit_ms=monotonic_ms();d->dirty=true;d->generation++;last_edit_ms=monotonic_ms();if(backup_id==d->id)backup_id=0;}d->cursor=r.cursor;editor_selection_doc=d->id;editor_selection_start=(size_t)(r.anchor<r.cursor?r.anchor:r.cursor);editor_selection_end=(size_t)(r.anchor>r.cursor?r.anchor:r.cursor);editor_selection_generation=d->generation;if(r.refused)status("Document capacity reached");*line=r.line;*col=r.column;total=r.line_count;
#ifdef CUI_CODE_EDITOR_VIEWPORT
 view_first=r.first_line;view_rows=r.visible_lines;
#else
 view_first=1;view_rows=0;
#endif
}cui_pop_id(ui);cui_pop_id(ui);}if(minimap&&!responsive_narrow()&&!perf_focus)preview_map(ui,d,*line,total);}
 ask_box(ui);}
 }else{cui_spacer(ui);cui_column(ui,.gap=10,.pad=28){cui_heading(ui,"Folio",1);cui_secondary(ui,"Native code editor  /  2.7.0 workbench");if(cui_button(ui,"New File     Ctrl+N",.icon=CUI_ICON_PLUS,.variant=CUI_BUTTON_GHOST))newdoc();if(cui_button(ui,"Open File     Ctrl+O",.icon=CUI_ICON_FILE_TEXT,.variant=CUI_BUTTON_GHOST))a.opening=true;if(cui_button(ui,"Open Folder",.icon=CUI_ICON_FOLDER_OPEN,.variant=CUI_BUTTON_GHOST))folder_picker=true;if(cui_button(ui,"Quick Open     Ctrl+P",.icon=CUI_ICON_SEARCH,.variant=CUI_BUTTON_GHOST))quick_open=true;}cui_spacer(ui);}
 }}
static void secondary_editor(cui_ctx*ui){Doc*d=NULL;for(int i=0;i<a.n;i++)if(a.d[i].id==split_id)d=&a.d[i];cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.gap=0){cui_row(ui,.pad=3){cui_text(ui,d?d->name:"Split editor",.width=CUI_FILL);if(cui_button(ui,"Close",.variant=CUI_BUTTON_GHOST))split_open=false;}if(d&&d!=current()){cui_push_id_int(ui,d->id);cui_push_id_int(ui,d->revision);AdvView*v=doc_uses_advanced(d)?advanced_get(d):NULL;if(v){v->read_only=doc_read_only(d);advanced_ui_draw(ui,v,font_size,indent,theme.syntax,NULL,0,NULL,0);d->cursor=(int)v->model.cursors[0].pos;}else{cui_code_editor_result r=cui_code_editor(ui,"secondary",d->code,CAP,.lang=lang(d),.height=-1,.size=font_size,.tab_size=indent,.read_only=doc_read_only(d));if(r.changed){last_edit_ms=monotonic_ms();d->dirty=true;d->generation++;last_edit_ms=monotonic_ms();if(backup_id==d->id)backup_id=0;}d->cursor=r.cursor;}cui_pop_id(ui);cui_pop_id(ui);}else cui_secondary(ui,"Select another tab in the primary editor.");}}
static void editors(cui_ctx*ui,int*line,int*col){if(split_open){cui_split(ui,responsive_narrow()?"edit-split-stacked":"edit-split",&editor_split,.vertical=responsive_narrow(),.min_first=responsive_narrow()?180:200,.min_second=responsive_narrow()?160:200){editor(ui,line,col);cui_split_next(ui);secondary_editor(ui);}}else editor(ui,line,col);}
static void workbench(cui_ctx*ui,int*line,int*col){if(output_panel&&!perf_focus){cui_split(ui,"vertical",&vertical_split,.vertical=true,.min_first=responsive_short()?140:180,.min_second=responsive_short()?90:120){editors(ui,line,col);cui_split_next(ui);output(ui);}}else editors(ui,line,col);}
typedef struct {const char *icon;const char *label;bool selected,focus;float *hover;bool *hot;} RailPaint;
static void paint_rail(cui_ctx*ui,cui_rect r,void *user){RailPaint *p=user;float h=*p->hover;
 /* Violet rail: icons only by default (52px at every width); the active
  * item sits in a rounded accent-tinted 42px tile (TH_ACTIVE with a faint
  * accent edge), hover is a quieter tile that clears on leave, keyboard
  * focus adds an accent ring and the tooltip names the item. The optional
  * Rail labels setting draws the icon above its label at 92px (>= 920px). */
 cui_rect tile=rail_labels()?(cui_rect){r.x+8,r.y+2,r.w-16,r.h-4}:(cui_rect){r.x+(r.w-42)/2,r.y+(r.h-42)/2,42,42};
 cui_corners rad=CUI_CORNERS(FOLIO_UI_RADIUS_PANEL+2);
 if(p->selected)cui_draw_rect_border(ui,tile,rad,CUI_RGB(theme.c[TH_ACTIVE]),CUI_RGB(theme_mix(theme.c[TH_ACTIVE],theme.c[TH_ACCENT],FOLIO_TINT_RAIL_TILE_BORDER)),1);
 else if(*p->hot)cui_draw_rect(ui,tile,rad,CUI_RGB(theme.c[TH_HOVER]));
 if(p->focus)cui_draw_rect_border(ui,tile,rad,cui_alpha(CUI_RGB(0),0),CUI_RGB(theme.c[TH_ACCENT]),2);
 cui_color fg=(p->selected||h>0.5f)?CUI_RGB(theme.c[TH_FG]):CUI_RGB(theme.c[TH_SECONDARY]);
 if(rail_labels()){cui_rect icon_rect={r.x,r.y+9,r.w,28};cui_draw_icon(ui,p->icon,icon_rect,(float)icon_size,fg);
  /* Two-word labels ("Source Control") wrap onto two centred lines. */
  const char *sp=strchr(p->label,' ');cui_text_metrics m=cui_measure_text(ui,CUI_FONT_BODY,12,p->label,-1);
  if(sp&&m.width>r.w-14){int n1=(int)(sp-p->label);cui_text_metrics a1=cui_measure_text(ui,CUI_FONT_BODY,12,p->label,n1),a2=cui_measure_text(ui,CUI_FONT_BODY,12,sp+1,-1);
   cui_draw_text(ui,CUI_FONT_BODY,12,(cui_vec2){r.x+(r.w-a1.width)/2,r.y+r.h-30},fg,p->label,n1);cui_draw_text(ui,CUI_FONT_BODY,12,(cui_vec2){r.x+(r.w-a2.width)/2,r.y+r.h-17},fg,sp+1,-1);}
  else{float lx=r.x+(r.w-m.width)/2;if(lx<r.x+2)lx=r.x+2;cui_draw_text(ui,CUI_FONT_BODY,12,(cui_vec2){lx,r.y+r.h-23},fg,p->label,-1);}return;}
 cui_rect icon_rect={r.x,r.y+(r.h-30)/2,r.w,30};cui_draw_icon(ui,p->icon,icon_rect,(float)icon_size*(1.0f+0.06f*h),fg);
}
static bool rail_icon(cui_ctx*ui,const char *id,const char *icon,const char *tip,bool selected){
 cui_push_id(ui,id);cui_id anim_id=cui_make_id(ui,"hover-animation");float *h=cui_state(ui,cui_make_id(ui,"hover-value"),sizeof(float));
 bool *hot=cui_state(ui,cui_make_id(ui,"hover-hot"),sizeof(bool));RailPaint p={icon,tip,selected,cui_focused_id(ui)==cui_make_id(ui,id),h,hot};cui_canvas_opts o={.focusable=true};cui_canvas_result r=cui_canvas_ex(ui,id,CUI_FILL,CUI_PX(rail_labels()?FOLIO_UI_RAIL_ITEM_EXPANDED:FOLIO_UI_RAIL_ITEM_HEIGHT),paint_rail,&p,sizeof p,&o);
 *hot=r.hovered;float v=cui_animate(ui,anim_id,r.hovered?1.0f:0.0f);*h=r.hovered?v:0.0f;cui_tooltip(ui,tip);cui_pop_id(ui);return r.clicked;
}

/* ---- Violet header controls -------------------------------------------
 * Canvas-drawn so they share the rail's states: hover wash, selected tint,
 * accent ring on keyboard focus (Tab reaches each one; Enter/Space click). */
typedef struct {const char *icon;bool selected,hot,focus;} HeaderIcon;
static void paint_header_icon(cui_ctx*ui,cui_rect r,void*user){HeaderIcon*h=user;cui_corners rad=CUI_CORNERS(FOLIO_UI_RADIUS_CONTROL);
 if(h->selected)cui_draw_rect(ui,r,rad,CUI_RGB(theme_tint(&theme,TH_HEADER,0.22f)));else if(h->hot)cui_draw_rect(ui,r,rad,CUI_RGB(theme.c[TH_HOVER]));
 if(h->focus)cui_draw_rect_border(ui,r,rad,cui_alpha(CUI_RGB(0),0),CUI_RGB(theme.c[TH_ACCENT]),2);
 cui_color fg=(h->selected||h->hot)?CUI_RGB(theme.c[TH_FG]):CUI_RGB(theme.c[TH_SECONDARY]);
 if(h->icon){cui_draw_icon(ui,h->icon,r,19,fg);return;}
 /* panel-right glyph (no CUI icon for it): window outline, right pane split */
 float cx=r.x+r.w/2,cy=r.y+r.h/2;cui_rect b={cx-9.5f,cy-8,19,16};
 if(h->selected)cui_draw_rect(ui,(cui_rect){cx+2.5f,cy-8,7,16},(cui_corners){0,3,3,0},cui_alpha(fg,0.35f));
 cui_draw_rect_border(ui,b,CUI_CORNERS(3),cui_alpha(CUI_RGB(0),0),fg,1.6f);cui_draw_line(ui,(cui_vec2){cx+2.5f,cy-8},(cui_vec2){cx+2.5f,cy+8},1.6f,fg);}
static bool header_icon(cui_ctx*ui,const char*id,const char*icon,const char*tip,bool selected){
 cui_push_id(ui,id);bool *hot=cui_state(ui,cui_make_id(ui,"hot"),sizeof(bool));HeaderIcon h={icon,selected,*hot,cui_focused_id(ui)==cui_make_id(ui,"btn")};cui_canvas_opts o={.focusable=true};
 cui_canvas_result r=cui_canvas_ex(ui,"btn",CUI_PX(36),CUI_PX(34),paint_header_icon,&h,sizeof h,&o);*hot=r.hovered;cui_tooltip(ui,tip);cui_pop_id(ui);return r.clicked;}
typedef struct {char hint[48];bool hot,focus;} CommandPill;
static void paint_command_pill(cui_ctx*ui,cui_rect r,void*user){CommandPill*c=user;cui_corners rad=CUI_CORNERS(FOLIO_UI_RADIUS_PILL);
 uint32_t fill=theme_tint(&theme,TH_HEADER,FOLIO_TINT_COMMAND+(c->hot?0.06f:0)),edge=theme_mix(theme.c[TH_BORDER],theme.c[TH_ACCENT],c->focus?0.9f:FOLIO_TINT_COMMAND_BORDER);
 cui_draw_rect_border(ui,r,rad,CUI_RGB(fill),CUI_RGB(edge),c->focus?2:1);
 cui_draw_icon(ui,CUI_ICON_SEARCH,(cui_rect){r.x+10,r.y,20,r.h},16,CUI_RGB(theme.c[TH_SECONDARY]));
 cui_push_clip(ui,(cui_rect){r.x,r.y,r.w-8,r.h});
 cui_text_metrics hm=cui_measure_text(ui,CUI_FONT_BODY,12,c->hint,-1);cui_text_metrics tm=cui_measure_text(ui,CUI_FONT_BODY,13,"Search or run command\xe2\x80\xa6",-1);
 cui_draw_text(ui,CUI_FONT_BODY,13,(cui_vec2){r.x+38,r.y+(r.h-tm.height)/2},CUI_RGB(theme.c[TH_SECONDARY]),"Search or run command\xe2\x80\xa6",-1);
 if(r.w>tm.width+hm.width+70)cui_draw_text(ui,CUI_FONT_MEDIUM,12,(cui_vec2){r.x+r.w-hm.width-14,r.y+(r.h-hm.height)/2},CUI_RGB(theme.c[TH_MUTED]),c->hint,-1);
 cui_pop_clip(ui);}
/* The pill opens Quick Open, as the old Search button did; the hint is the
 * real, rebindable shortcut, not the mockup's Cmd K. */
static bool command_pill(cui_ctx*ui,float width){cui_push_id(ui,"command-pill");bool *hot=cui_state(ui,cui_make_id(ui,"hot"),sizeof(bool));CommandPill c={{0},*hot,cui_focused_id(ui)==cui_make_id(ui,"pill")};snprintf(c.hint,sizeof c.hint,"%s",cui_shortcut_label(ui,bindings[4].combo));
 cui_canvas_opts o={.focusable=true};cui_canvas_result r=cui_canvas_ex(ui,"pill",CUI_PX(width),CUI_PX(FOLIO_UI_COMMAND_HEIGHT),paint_command_pill,&c,sizeof c,&o);*hot=r.hovered;cui_tooltip(ui,"Search files or run a command");cui_pop_id(ui);return r.clicked;}

/* ---- Settings workspace ------------------------------------------------
 * Layout: a header (title, search, Done), a category list on the left and
 * a centred column of section cards. Each row is a label with a one-line
 * description on the left and its control on the right. Search filters
 * rows across every category. Nothing here runs unless Settings is open,
 * and nothing animates, so it adds no idle work. */
enum { SET_APPEARANCE, SET_WORKBENCH, SET_EDITOR, SET_LANGUAGES, SET_KEYBOARD, SET_AGENT, SET_PERFORMANCE, SET_COUNT };
static const char *const set_names[SET_COUNT]={"Appearance","Workbench","Editor","Languages","Keyboard","AI Agent","Performance"};
static const char *set_icons[SET_COUNT];
static char settings_query[64];
static int settings_category;
static bool set_gpu_start, set_gpu_start_known;
static double set_rss_mib=-1;
static int set_rows; /* rows drawn in the current card, for separators */

static bool set_ci_contains(const char *hay,const char *needle){
    if(!needle||!needle[0])return true;
    if(!hay)return false;
    size_t n=strlen(needle);
    for(const char *p=hay;*p;p++){
        size_t i=0;
        while(i<n&&p[i]&&tolower((unsigned char)p[i])==tolower((unsigned char)needle[i]))i++;
        if(i==n)return true;
    }
    return false;
}
static bool set_match(const char *label,const char *desc){
    return !settings_query[0]||set_ci_contains(label,settings_query)||set_ci_contains(desc,settings_query);
}
/* A category's section is drawn when it is the open category, or when a
 * search is active and one of its keywords matches. */
static bool set_show(int category,const char *keywords){
    if(settings_query[0])return set_ci_contains(keywords,settings_query);
    return settings_category==category;
}
#if defined(_WIN32)
static void set_rss_refresh(void){set_rss_mib=folio_rss_mib();}
#elif defined(__APPLE__)
#include <mach/mach.h>
static void set_rss_refresh(void){
    mach_task_basic_info_data_t info;mach_msg_type_number_t count=MACH_TASK_BASIC_INFO_COUNT;
    set_rss_mib=task_info(mach_task_self(),MACH_TASK_BASIC_INFO,(task_info_t)&info,&count)==KERN_SUCCESS?(double)info.resident_size/(1024.0*1024.0):-1;
}
#else
static void set_rss_refresh(void){
    FILE *f=fopen("/proc/self/statm","r");long pages=0,resident=0;
    if(f){if(fscanf(f,"%ld %ld",&pages,&resident)!=2)resident=0;fclose(f);}
    set_rss_mib=resident>0?(double)resident*(double)sysconf(_SC_PAGESIZE)/(1024.0*1024.0):-1;
}
#endif
static void set_section_header(cui_ctx *ui,const char *icon,const char *title,const char *desc){
    cui_row(ui,.pad_x=18,.pad_top=16,.pad_bottom=12,.gap=12,.align=CUI_ALIGN_CENTER){
        cui_box(ui,.width=CUI_PX(32),.height=CUI_PX(32),.radius=8,.bg=CUI_COLOR_ACCENT_SUBTLE,.align=CUI_ALIGN_CENTER,.justify=CUI_JUSTIFY_CENTER){
            cui_text(ui,icon,.font=CUI_FONT_ICONS,.size=16,.color=CUI_COLOR_ACCENT,.align=CUI_TEXT_CENTER);
        }
        cui_column(ui,.width=CUI_FILL,.gap=2){
            cui_text(ui,title,.font=CUI_FONT_MEDIUM,.size=FOLIO_TYPE_TITLE,.nowrap=true);
            if(desc)cui_text(ui,desc,.size=FOLIO_TYPE_CAPTION+1,.color=CUI_COLOR_TEXT_SECONDARY);
        }
    }
    set_rows=0;
}
/* Opens a row: separator, then label + description. The caller draws the
 * control and closes the row with set_row_end(). */
static void set_row_begin(cui_ctx *ui,const char *label,const char *desc){
    cui_push_id(ui,label);
    cui_separator(ui);
    set_rows++;
    cui_row_begin(ui,&(cui_box){.pad_x=18,.pad_y=12,.gap=16,.align=CUI_ALIGN_CENTER});
    cui_column(ui,.width=CUI_FILL,.gap=3){
        cui_text(ui,label,.font=CUI_FONT_MEDIUM);
        if(desc&&!responsive_tiny())cui_text(ui,desc,.size=FOLIO_TYPE_CAPTION+1,.color=CUI_COLOR_TEXT_SECONDARY);
    }
}
static void set_row_end(cui_ctx *ui){cui_box_end(ui);cui_pop_id(ui);}
static bool set_switch(cui_ctx *ui,const char *label,const char *desc,bool *v){
    if(!set_match(label,desc))return false;
    set_row_begin(ui,label,desc);bool changed=cui_switch(ui,"",v);set_row_end(ui);
    if(changed)settings_save();
    return changed;
}
static bool set_stepper(cui_ctx *ui,const char *label,const char *desc,int *n,int lo,int hi,const char *unit){
    if(!set_match(label,desc))return false;
    int before=*n;
    set_row_begin(ui,label,desc);
    cui_row(ui,.gap=4,.align=CUI_ALIGN_CENTER,.pad=3,.radius=8,.border=1,.border_color=CUI_COLOR_BORDER_SUBTLE,.bg=CUI_COLOR_SURFACE_MUTED){
        if(cui_icon_button(ui,CUI_ICON_MINUS,.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST,.tooltip="Smaller",.disabled=*n<=lo)&&*n>lo)(*n)--;
        char value[32];snprintf(value,sizeof value,"%d%s",*n,unit?unit:"");
        cui_text(ui,value,.font=CUI_FONT_MEDIUM,.tabular=true,.align=CUI_TEXT_CENTER,.width=CUI_PX(46),.nowrap=true);
        if(cui_icon_button(ui,CUI_ICON_PLUS,.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST,.tooltip="Larger",.disabled=*n>=hi)&&*n<hi)(*n)++;
    }
    set_row_end(ui);
    if(*n!=before)settings_save();
    return *n!=before;
}
static bool set_choice(cui_ctx *ui,const char *label,const char *desc,const char *const *items,int count,int *index){
    if(!set_match(label,desc))return false;
    set_row_begin(ui,label,desc);bool changed=cui_segmented(ui,label,items,count,index,.size=CUI_SIZE_SM);set_row_end(ui);
    return changed;
}
static bool set_action(cui_ctx *ui,const char *label,const char *desc,const char *button,const char *icon,bool primary){
    if(!set_match(label,desc))return false;
    set_row_begin(ui,label,desc);
    bool hit=cui_button(ui,button,.icon=icon,.size=CUI_SIZE_SM,.variant=primary?CUI_BUTTON_PRIMARY:CUI_BUTTON_SECONDARY);
    set_row_end(ui);
    return hit;
}
static void set_info(cui_ctx *ui,const char *label,const char *desc,const char *value){
    if(!set_match(label,desc))return;
    set_row_begin(ui,label,desc);
    cui_text(ui,value,.font=CUI_FONT_MONO,.size=FOLIO_TYPE_CAPTION+1,.color=CUI_COLOR_TEXT_SECONDARY,.nowrap=true);
    set_row_end(ui);
}
/* Theme tile: a miniature of the window in the theme's own colours. */
static void set_theme_grid(cui_ctx *ui){
    cui_box(ui,.dir=CUI_GRID,.min_column_width=responsive_tiny()?120:150,.gap=10,.pad_x=18,.pad_bottom=16){
        for(int i=0;i<FOLIO_THEME_BUILTIN_COUNT;i++){
            Theme t;theme_builtin(&t,i);
            bool selected=!strcmp(t.name,theme.name);
            cui_push_id_int(ui,i);
            bool clicked=cui_card_begin(ui,&(cui_card_opts){.hoverable=true,.selected=selected,.pad=8,.gap=8});
            {
                /* Window miniature: header, rail, sidebar, editor lines. */
                cui_column(ui,.height=CUI_PX(64),.radius=6,.clip=true,.bg=CUI_RGB(t.c[TH_BG]),.border=1,.border_color=CUI_RGB(t.c[TH_BORDER])){
                    cui_box(ui,.height=CUI_PX(10),.bg=CUI_RGB(t.c[TH_HEADER])){}
                    cui_row(ui,.height=CUI_FILL){
                        cui_box(ui,.width=CUI_PX(10),.bg=CUI_RGB(t.c[TH_RAIL])){}
                        cui_column(ui,.width=CUI_PX(34),.bg=CUI_RGB(t.c[TH_SIDE]),.pad=5,.gap=4){
                            cui_box(ui,.height=CUI_PX(3),.width=CUI_PX(20),.radius=2,.bg=CUI_RGB(t.c[TH_MUTED])){}
                            cui_box(ui,.height=CUI_PX(3),.width=CUI_PX(14),.radius=2,.bg=CUI_RGB(t.c[TH_MUTED])){}
                            cui_box(ui,.height=CUI_PX(3),.width=CUI_PX(22),.radius=2,.bg=CUI_RGB(t.c[TH_ACCENT])){}
                        }
                        cui_column(ui,.width=CUI_FILL,.pad=6,.gap=4){
                            cui_box(ui,.height=CUI_PX(3),.width=CUI_PX(34),.radius=2,.bg=CUI_RGB(t.syntax[SYN_KEYWORD])){}
                            cui_box(ui,.height=CUI_PX(3),.width=CUI_PX(48),.radius=2,.bg=CUI_RGB(t.c[TH_FG])){}
                            cui_box(ui,.height=CUI_PX(3),.width=CUI_PX(26),.radius=2,.bg=CUI_RGB(t.syntax[SYN_STRING])){}
                            cui_box(ui,.height=CUI_PX(3),.width=CUI_PX(40),.radius=2,.bg=CUI_RGB(t.c[TH_SECONDARY])){}
                        }
                    }
                    cui_box(ui,.height=CUI_PX(5),.bg=CUI_RGB(t.c[TH_STATUS])){}
                }
                cui_row(ui,.gap=6,.align=CUI_ALIGN_CENTER){
                    cui_text(ui,t.name,.font=selected?CUI_FONT_MEDIUM:CUI_FONT_BODY,.size=FOLIO_TYPE_CAPTION+1,.nowrap=true,.width=CUI_FILL);
                    if(selected)cui_text(ui,CUI_ICON_CHECK,.font=CUI_FONT_ICONS,.size=13,.color=CUI_COLOR_ACCENT);
                    else cui_text(ui,t.dark?CUI_ICON_MOON:CUI_ICON_SUN,.font=CUI_FONT_ICONS,.size=12,.color=CUI_COLOR_TEXT_MUTED);
                }
            }
            cui_card_end(ui);
            cui_pop_id(ui);
            if(clicked&&!selected)choose_theme(ui,i);
        }
    }
}
static void set_close(void){settings_save();keys_save();settings_open=false;}
static void settings_workspace(cui_ctx*ui){
    if(!set_icons[0]){
        set_icons[SET_APPEARANCE]=CUI_ICON_PALETTE;set_icons[SET_WORKBENCH]=CUI_ICON_LAYOUT_DASHBOARD;
        set_icons[SET_EDITOR]=CUI_ICON_CODE;set_icons[SET_LANGUAGES]=CUI_ICON_TYPE;
        set_icons[SET_KEYBOARD]=CUI_ICON_KEYBOARD;set_icons[SET_AGENT]=CUI_ICON_SPARKLES;
        set_icons[SET_PERFORMANCE]=CUI_ICON_CPU;
    }
    if(!set_gpu_start_known){set_gpu_start=gpu_render;set_gpu_start_known=true;}
    bool tiny=responsive_tiny(),narrow=responsive_narrow();
    cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.gap=0,.bg=CUI_COLOR_BACKGROUND){
        /* Header */
        cui_row(ui,.pad_x=tiny?12:24,.pad_y=tiny?10:14,.gap=12,.align=CUI_ALIGN_CENTER){
            cui_column(ui,.gap=2){
                cui_text(ui,"Settings",.font=CUI_FONT_MEDIUM,.size=20,.nowrap=true);
                if(!narrow)cui_text(ui,"Changes apply right away and are saved to ~/.folio-settings",.size=FOLIO_TYPE_CAPTION+1,.color=CUI_COLOR_TEXT_SECONDARY,.nowrap=true);
            }
            cui_spacer(ui);
            cui_search(ui,"settings-query",settings_query,sizeof settings_query,.placeholder="Search settings",.width=CUI_PX(tiny?140:narrow?200:300));
            if(cui_button(ui,tiny?"":"Done",.icon=CUI_ICON_CHECK,.variant=CUI_BUTTON_PRIMARY,.tooltip="Save and close settings"))set_close();
        }
        cui_separator(ui);
        cui_row(ui,.width=CUI_FILL,.height=CUI_FILL,.gap=0){
            /* Category list */
            cui_column(ui,.width=CUI_PX(tiny?52:narrow?168:220),.height=CUI_FILL,.pad=tiny?6:12,.gap=2,.bg=CUI_COLOR_SURFACE_MUTED){
                if(!tiny)cui_text(ui,"PREFERENCES",.font=CUI_FONT_MEDIUM,.size=FOLIO_TYPE_CAPTION,.color=CUI_COLOR_TEXT_MUTED);
                if(!tiny)cui_gap(ui,6);
                for(int i=0;i<SET_COUNT;i++){
                    bool sel=!settings_query[0]&&settings_category==i;
                    cui_push_id_int(ui,i);
                    if(tiny){if(cui_icon_button(ui,set_icons[i],.tooltip=set_names[i],.variant=sel?CUI_BUTTON_SECONDARY:CUI_BUTTON_GHOST,.selected=sel)){settings_category=i;settings_query[0]=0;}}
                    else if(cui_nav_item(ui,set_names[i],.icon=set_icons[i],.selected=sel,.group="settings-nav")){settings_category=i;settings_query[0]=0;if(i==SET_PERFORMANCE)set_rss_refresh();}
                    cui_pop_id(ui);
                }
                cui_spacer(ui);
                if(!tiny){
                    cui_separator(ui);
                    cui_text(ui,"Folio 2.7.0",.size=FOLIO_TYPE_CAPTION,.color=CUI_COLOR_TEXT_MUTED);
                }
            }
            cui_separator(ui);
            /* Content */
            cui_scroll(ui,.id="settings-scroll",.width=CUI_FILL,.height=CUI_FILL){
                cui_column(ui,.width=CUI_FILL,.max_width=820,.pad_x=tiny?10:28,.pad_y=tiny?12:22,.gap=16){
                    if(!settings_query[0]){
                        cui_column(ui,.gap=4){
                            cui_text(ui,set_names[settings_category],.font=CUI_FONT_MEDIUM,.size=22);
                            static const char *const blurbs[SET_COUNT]={
                                "Colour theme, file icons and interface text size.",
                                "Layout of the activity rail, sidebar and panels.",
                                "How the editor looks and behaves while you type.",
                                "Syntax highlighting definitions, built-in and custom.",
                                "Rebind any command. Click a shortcut, then press the new keys.",
                                "Optional external model. Edits and commands always ask unless you allow them here.",
                                "Rendering and memory. Folio idles at zero CPU with no background redraws."};
                            cui_text(ui,blurbs[settings_category],.color=CUI_COLOR_TEXT_SECONDARY);
                        }
                    }
                    bool any=false;
                    /* Appearance */
                    if(set_show(SET_APPEARANCE,"Appearance colour color theme dark light slate import export icon")){
                        any=true;
                        cui_column(ui,.bg=CUI_COLOR_SURFACE,.border=1,.border_color=CUI_COLOR_BORDER_SUBTLE,.radius=10,.clip=true){
                            set_section_header(ui,CUI_ICON_PALETTE,"Colour theme","Pick a built-in theme. The window updates instantly.");
                            set_theme_grid(ui);
                            if(set_action(ui,"Custom theme","Import a VS Code-style JSON theme, or export the current one.","Import / export",CUI_ICON_DOWNLOAD,false))theme_open=true;
                            if(set_action(ui,"File icon theme","Replace the Explorer's file icons with an icon theme folder.","Import icons",CUI_ICON_FOLDER,false))icons_picker=true;
                        }
                    }
                    if(set_show(SET_APPEARANCE,"Appearance text font size interface terminal icon")){
                        any=true;
                        cui_column(ui,.bg=CUI_COLOR_SURFACE,.border=1,.border_color=CUI_COLOR_BORDER_SUBTLE,.radius=10,.clip=true){
                            set_section_header(ui,CUI_ICON_TYPE,"Text size",NULL);
                            set_stepper(ui,"Interface font size","Menus, sidebar, tabs and dialogs.",&ui_size,10,20," pt");
                            int ed=(int)font_size;if(set_stepper(ui,"Editor font size","Code in the editor and split views.",&ed,9,32," pt"))font_size=ed;
                            set_stepper(ui,"Terminal font size","Integrated terminal and task output.",&terminal_size,9,28," pt");
                            set_stepper(ui,"Activity icon size","Icons in the activity rail.",&icon_size,16,40," px");
                        }
                    }
                    /* Workbench */
                    if(set_show(SET_WORKBENCH,"Workbench layout sidebar right rail labels density compact motion animation")){
                        any=true;
                        cui_column(ui,.bg=CUI_COLOR_SURFACE,.border=1,.border_color=CUI_COLOR_BORDER_SUBTLE,.radius=10,.clip=true){
                            set_section_header(ui,CUI_ICON_PANEL_LEFT,"Layout",NULL);
                            set_switch(ui,"Sidebar on the right","Move the Explorer to the right edge of the window.",&sidebar_right);
                            set_switch(ui,"Rail labels","Show names under the activity rail icons.",&rail_expanded);
                            static const char *const dens[]={"Reference","Compact"};int d=density_compact?1:0;
                            if(set_choice(ui,"Density","Compact shrinks spacing to 0.8x for small screens.",dens,2,&d)){density_compact=d==1;settings_save();}
                            set_switch(ui,"Reduce motion","Turn off sliding highlights and other transitions.",&reduced_motion);
                        }
                    }
                    /* Editor */
                    if(set_show(SET_EDITOR,"Editor advanced minimap overview indent spaces tab")){
                        any=true;
                        cui_column(ui,.bg=CUI_COLOR_SURFACE,.border=1,.border_color=CUI_COLOR_BORDER_SUBTLE,.radius=10,.clip=true){
                            set_section_header(ui,CUI_ICON_CODE,"Editing",NULL);
                            set_switch(ui,"Advanced editor","Multi-cursor, folding and large-file editing engine.",&advanced_mode);
                            set_switch(ui,"Overview ruler","Minimap of the document beside the scrollbar.",&minimap);
                            static const char *const ind[]={"2 spaces","4 spaces"};int k=indent==4?1:0;
                            if(set_choice(ui,"Indentation","Spaces inserted for Tab and auto-indent.",ind,2,&k)){indent=k?4:2;settings_save();}
                        }
                    }
                    /* Languages */
                    if(set_show(SET_LANGUAGES,"Languages syntax highlighting custom import create reload json")){
                        any=true;
                        cui_column(ui,.bg=CUI_COLOR_SURFACE,.border=1,.border_color=CUI_COLOR_BORDER_SUBTLE,.radius=10,.clip=true){
                            char sub[96];snprintf(sub,sizeof sub,"%d languages available, %d custom",syntax_language_count()-1,syntax_custom_language_count());
                            set_section_header(ui,CUI_ICON_TYPE,"Syntax languages",sub);
                            if(set_action(ui,"Import language","Add a JSON definition. Custom definitions override built-in extensions.","Import",CUI_ICON_DOWNLOAD,false))language_picker=true;
                            if(set_action(ui,"Create language","Start a new definition from a template in the editor.","Create",CUI_ICON_PLUS,false))create_custom_language();
                            if(set_action(ui,"Reload languages","Re-read custom definitions from disk.","Reload",CUI_ICON_REFRESH_CW,false))reload_custom_languages(true);
                        }
                    }
                    /* Keyboard */
                    if(set_show(SET_KEYBOARD,"Keyboard shortcuts keys bindings reset")){
                        any=true;
                        cui_column(ui,.bg=CUI_COLOR_SURFACE,.border=1,.border_color=CUI_COLOR_BORDER_SUBTLE,.radius=10,.clip=true){
                            set_section_header(ui,CUI_ICON_KEYBOARD,"Keyboard shortcuts","Use a modifier or a function key. Duplicates are rejected.");
                            for(size_t i=0;i<BIND_COUNT;i++){
                                if(settings_query[0]&&!set_ci_contains(bindings[i].label,settings_query)&&!set_ci_contains("Keyboard shortcuts keys bindings",settings_query))continue;
                                cui_push_id_int(ui,(int)i);
                                set_row_begin(ui,bindings[i].label,NULL);
                                cui_key_combo old=bindings[i].combo;
                                if(cui_shortcut_recorder(ui,"binding",&bindings[i].combo,.width=CUI_PX(tiny?132:180))){
                                    bool conflict=bindings[i].combo.key<=0||bindings[i].combo.key>=CUI_KEY_COUNT||(!bindings[i].combo.mods&&(bindings[i].combo.key<CUI_KEY_F1||bindings[i].combo.key>CUI_KEY_F12));
                                    for(size_t j=0;j<BIND_COUNT;j++)if(i!=j&&bindings[j].combo.key==bindings[i].combo.key&&bindings[j].combo.mods==bindings[i].combo.mods)conflict=true;
                                    if(conflict){bindings[i].combo=old;status("Invalid or duplicate shortcut");}else keys_save();
                                }
                                set_row_end(ui);
                                cui_pop_id(ui);
                            }
                            if(set_action(ui,"Reset shortcuts","Restore every binding to its default.","Reset all",CUI_ICON_ROTATE_CCW,false)){for(size_t i=0;i<BIND_COUNT;i++)bindings[i].combo=defaults[i];keys_save();}
                        }
                    }
                    /* AI Agent */
                    if(set_show(SET_AGENT,"AI Agent model provider endpoint key approve auto commands edits read openai anthropic")){
                        any=true;
                        cui_column(ui,.bg=CUI_COLOR_SURFACE,.border=1,.border_color=CUI_COLOR_BORDER_SUBTLE,.radius=10,.clip=true){
                            set_section_header(ui,CUI_ICON_SPARKLES,"Model","Folio talks to the model only when you send a message.");
                            set_info(ui,"Provider",NULL,agent.config.provider==AGENT_PROVIDER_ANTHROPIC?"Anthropic":"OpenAI-compatible");
                            set_info(ui,"Model",NULL,agent.config.model[0]?agent.config.model:"Not set");
                            if(!tiny)set_info(ui,"Endpoint",NULL,agent.config.base_url[0]?agent.config.base_url:"Default");
                            set_info(ui,"API key",NULL,agent.config.api_key[0]?"Saved (hidden)":"Not set");
                            if(set_action(ui,"Provider, model and key","Change where requests go and which key is used.","Configure",CUI_ICON_SLIDERS_HORIZONTAL,true))agent_settings_open=true;
                        }
                        cui_column(ui,.bg=CUI_COLOR_SURFACE,.border=1,.border_color=CUI_COLOR_BORDER_SUBTLE,.radius=10,.clip=true){
                            set_section_header(ui,CUI_ICON_CHECK,"Approvals","Anything not allowed here asks you first, with a diff or the exact command.");
                            bool changed=false;
                            changed|=set_switch(ui,"Read files without asking","Reading, listing and searching inside the open folder.",&agent.config.auto_read);
                            changed|=set_switch(ui,"Apply edits without asking","Writing and replacing file contents.",&agent.config.auto_edit);
                            changed|=set_switch(ui,"Run commands without asking","Shell commands in the workspace. Leave off unless you trust the model.",&agent.config.auto_command);
                            if(changed&&agent.config_path[0]&&agent_config_save(&agent.config,agent.config_path))status("Could not save agent settings");
                        }
                    }
                    /* Performance */
                    if(set_show(SET_PERFORMANCE,"Performance gpu rendering memory ram renderer cpu restart")){
                        any=true;
                        if(set_rss_mib<0)set_rss_refresh();
                        cui_column(ui,.bg=CUI_COLOR_SURFACE,.border=1,.border_color=CUI_COLOR_BORDER_SUBTLE,.radius=10,.clip=true){
                            set_section_header(ui,CUI_ICON_CPU,"Rendering and memory",NULL);
                            set_switch(ui,"GPU rendering","Smoother on 4K screens, but loads the GL driver: about 40 MB more RAM.",&gpu_render);
                            if(gpu_render!=set_gpu_start&&set_match("GPU rendering",NULL))
                                cui_row(ui,.pad_x=18,.pad_bottom=12){cui_alert(ui,"Restart Folio to switch renderer",.description="The current window keeps its renderer until the next launch.");}
                            if(set_match("Memory in use","Resident memory of this Folio process right now.")){
                                set_row_begin(ui,"Memory in use","Resident memory of this Folio process, read from /proc.");
                                char mem[48];if(set_rss_mib>=0)snprintf(mem,sizeof mem,"%.1f MiB",set_rss_mib);else snprintf(mem,sizeof mem,"Unavailable");
                                cui_text(ui,mem,.font=CUI_FONT_MONO,.tabular=true,.nowrap=true);
                                if(cui_icon_button(ui,CUI_ICON_REFRESH_CW,.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST,.tooltip="Measure again"))set_rss_refresh();
                                set_row_end(ui);
                            }
                        }
                    }
                    if(!any)cui_empty_state(ui,"No matching settings",.description="Try another word, or clear the search.",.icon=CUI_ICON_SEARCH);
                }
            }
        }
    }
}
static json_object *member(json_object*j,const char*k){json_object*v=NULL;return j&&json_object_object_get_ex(j,k,&v)?v:NULL;}
static const char *jstr(json_object*j,const char*k){json_object*v=member(j,k);return v&&json_object_is_type(v,json_type_string)?json_object_get_string(v):NULL;}
static void language_reset(void){semantic_count=0;semantic_doc=0;for(int i=0;i<SERVER_MAX;i++){if(server_slots[i].ctx){lsp_stop(server_slots[i].ctx);free(server_slots[i].ctx);}memset(&server_slots[i],0,sizeof server_slots[i]);}server_active=&server_empty;memset(&server_empty,0,sizeof server_empty);pending_server=NULL;server_root[0]=server_tool[0]=0;synced_id=0;last_sync_check_ms=0;pending_id=0;if(language_result){json_object_put(language_result);language_result=NULL;}lsp_result_open=false;}
static ServerSlot *slot_for(const char*tool,bool create){for(int i=0;i<SERVER_MAX;i++)if(server_slots[i].ctx&&!strcmp(server_slots[i].tool,tool))return &server_slots[i];if(!create)return NULL;for(int i=0;i<SERVER_MAX;i++)if(!server_slots[i].ctx){ServerSlot*s=&server_slots[i];s->ctx=calloc(1,sizeof *s->ctx);if(!s->ctx)return NULL;snprintf(s->tool,sizeof s->tool,"%s",tool);s->epoch=++server_epoch;char*canonical=realpath(root,NULL);int rc=canonical?lsp_start(s->ctx,tool,canonical):-1;free(canonical);if(rc)snprintf(s->ctx->error,sizeof s->ctx->error,"Could not start %s",tool);return s;}return NULL;}
static bool slot_owns_doc(ServerSlot*s,Doc*d){const char*t=lsp_tool(mode(d));return d->path[0]=='/'&&t&&!strcmp(t,s->tool);}
static void sync_slot(ServerSlot*s,Doc*active,bool quiet){Lsp*l=s->ctx;if(!l->ready||!quiet)return;for(int i=0;i<l->doc_count;){char path[PATH];if(lsp_path(l->docs[i].uri,path,sizeof path)){i++;continue;}bool found=false;for(int j=0;j<a.n;j++)if(slot_owns_doc(s,&a.d[j])&&!strcmp(a.d[j].path,path)){found=true;break;}if(!found&&!lsp_close_document(l,path))continue;i++;}
 /* Prioritize the focused file; then queue at most two other changed buffers. */
 int budget=3;for(int k=-1;k<a.n&&budget;k++){Doc*d=k<0?active:&a.d[k];if(!d||(k>=0&&d==active)||!slot_owns_doc(s,d))continue;bool is_active=d==active;if(d->lsp_epoch!=s->epoch||d->lsp_generation!=d->generation){if(l->tn-l->ts>2u*CAP)break;if(!lsp_sync_document(l,d->path,lsp_language(mode(d)),d->code,is_active)){d->lsp_epoch=s->epoch;d->lsp_generation=d->generation;budget--;}}else if(is_active)lsp_activate(l,d->path);}}
static void language_tick(bool force){
 if(!lsp_enabled)return;
 if(strcmp(trusted_root,root)){language_reset();lsp_enabled=false;status("Workspace changed; enable language servers again if trusted");return;}
 Doc*d=current();const char*tool=d&&d->path[0]=='/'?lsp_tool(mode(d)):NULL;ServerSlot*slot=tool?slot_for(tool,true):NULL;
 Lsp*prev=server_active;server_active=slot?slot->ctx:&server_empty;if(prev!=server_active||!d||d->id!=synced_id){synced_id=0;last_sync_check_ms=0;if(slot&&d)lsp_activate(slot->ctx,d->path);}snprintf(server_tool,sizeof server_tool,"%s",tool?tool:"");
 for(int i=0;i<SERVER_MAX;i++)if(server_slots[i].ctx)lsp_poll(server_slots[i].ctx);
 unsigned long long now=monotonic_ms();bool fresh=d&&slot&&(synced_id!=d->id||d->lsp_epoch!=slot->epoch);bool quiet=force||fresh||(now-last_edit_ms>=180&&now-last_sync_check_ms>=100);
 if(quiet){last_sync_check_ms=now;for(int i=0;i<SERVER_MAX;i++)if(server_slots[i].ctx)sync_slot(&server_slots[i],d,true);}
 if(d&&slot&&server.ready&&d->lsp_epoch==slot->epoch&&d->lsp_generation==d->generation){if(synced_id!=d->id||quiet){lsp_activate(&server,d->path);if(synced_id!=d->id||strcmp(synced,d->code)){strcpy(synced,d->code);synced_id=d->id;}}}
 if(pending_id>0&&time(NULL)-pending_since>10){if(pending_server)lsp_discard(pending_server,pending_id);pending_id=0;pending_server=NULL;status("Language request timed out");}
 if(pending_id>0&&pending_server){json_object*r=lsp_take(pending_server,pending_id);if(r){if(pending_kind==6){if(d&&pending_server==server_active&&d->id==pending_doc&&server.version==pending_version&&!strcmp(synced,d->code)){semantic_count=0;if(semantic_decode(d->code,member(member(r,"result"),"data"),server.semantic_legend,semantic_spans,8192,&semantic_count))semantic_count=0;semantic_doc=d->id;semantic_generation=d->generation;semantic_epoch=d->lsp_epoch;semantic_version=server.version;}json_object_put(r);}else if(d&&pending_server==server_active&&d->id==pending_doc&&server.version==pending_version&&d->cursor==pending_cursor&&!strcmp(synced,d->code)){if(language_result)json_object_put(language_result);language_result=r;lsp_result_open=true;}else json_object_put(r);pending_id=0;pending_server=NULL;}}
 if(!lsp_result_open&&semantic_enabled&&d&&doc_uses_advanced(d)&&quiet&&!force&&d&&server.ready&&server.semantic_legend&&synced_id==d->id&&d->lsp_generation==d->generation&&pending_id<=0&&(semantic_doc!=d->id||semantic_generation!=d->generation||semantic_epoch!=d->lsp_epoch||semantic_version!=server.version)){pending_id=lsp_request(&server,"textDocument/semanticTokens/full",0,0);if(pending_id>0){pending_server=server_active;pending_doc=d->id;pending_kind=6;pending_version=server.version;pending_since=time(NULL);semantic_doc=d->id;semantic_generation=d->generation;semantic_epoch=d->lsp_epoch;semantic_version=server.version;semantic_count=0;}}
}
static void language_request(int kind){language_tick(true);Doc*d=current();if(!lsp_enabled||!server.ready||!d||synced_id!=d->id||strcmp(synced,d->code)||pending_id>0){status("Language server not ready; use Language > Start server");return;}
 int line,col;lsp_position(d->code,(size_t)clamp(d->cursor,0,(int)strlen(d->code)),&line,&col);const char*m=kind==1?"textDocument/completion":kind==2?"textDocument/hover":kind==4?"textDocument/references":kind==5?"textDocument/rename":"textDocument/definition";
 pending_id=lsp_request_ex(&server,m,line,col,kind==5?rename_name:NULL);pending_server=server_active;pending_doc=d->id;pending_kind=kind;pending_version=server.version;pending_cursor=d->cursor;pending_since=time(NULL);status(pending_id>0?"Language request sent":"Language request failed");}
static void completion_insert(json_object*item){Doc*d=current();if(!d||d->id!=pending_doc||server.version!=pending_version||d->cursor!=pending_cursor||strcmp(synced,d->code)){status("Completion expired");return;}
 if(json_object_get_int(member(item,"insertTextFormat"))==2||member(item,"additionalTextEdits")||member(item,"command")){status("Complex completion not supported");return;}
 const char*text=jstr(item,"insertText");json_object*edit=member(item,"textEdit");size_t lo=(size_t)clamp(d->cursor,0,(int)strlen(d->code)),hi=lo;
 if(edit){json_object*r=member(edit,"range"),*st=member(r,"start"),*en=member(r,"end");text=jstr(edit,"newText");if(!st||!en||lsp_offset(d->code,json_object_get_int(member(st,"line")),json_object_get_int(member(st,"character")),&lo)||lsp_offset(d->code,json_object_get_int(member(en,"line")),json_object_get_int(member(en,"character")),&hi)){status("Unsupported completion edit");return;}}
 else {size_t end;if(edit_word(d->code,lo,&lo,&end))hi=end;}
 if(!text)text=jstr(item,"label");
 if(!text||hi<lo||strlen(d->code)-(hi-lo)+strlen(text)>=CAP){status("Invalid completion");return;}snapshot(d);size_t n=strlen(text);memmove(d->code+lo+n,d->code+hi,strlen(d->code+hi)+1);memcpy(d->code+lo,text,n);d->dirty=true;d->generation++;last_edit_ms=monotonic_ms();d->revision++;lsp_result_open=false;status("Completion inserted");}
static void definition_open(json_object*loc){const char*uri=jstr(loc,"uri");json_object*r=member(loc,"range");if(!uri){uri=jstr(loc,"targetUri");r=member(loc,"targetSelectionRange");}char path[PATH];if(!uri||lsp_path(uri,path,sizeof path)){status("Unsupported definition URI");return;}load(path);if(current()&&!strcmp(current()->path,path)){goto_line=json_object_get_int(member(member(r,"start"),"line"))+1;lsp_result_open=false;}}
static bool rename_add(const char*uri,json_object*edits){char path[PATH];if(!uri||lsp_path(uri,path,sizeof path)||rename_count==MAX)return false;Doc*d=NULL;for(int i=0;i<a.n;i++)if(!strcmp(a.d[i].path,path))d=&a.d[i];if(!d)return false;for(int i=0;i<rename_count;i++)if(rename_targets[i].id==d->id)return false;char*out=lsp_apply_edits(d->code,edits,CAP);if(!out)return false;rename_targets[rename_count++]=(RenameTarget){d->id,d->generation,out};return true;}
static bool rename_plan(json_object*r){rename_clear();json_object*changes=member(r,"changes"),*docs=member(r,"documentChanges");if(changes&&json_object_is_type(changes,json_type_object)){json_object_object_foreach(changes,uri,edits){if(!rename_add(uri,edits))goto fail;}}else if(docs&&json_object_is_type(docs,json_type_array)){for(size_t i=0;i<json_object_array_length(docs);i++){json_object*j=json_object_array_get_idx(docs,i),*td=member(j,"textDocument"),*ver=member(td,"version");const char*uri=jstr(td,"uri");if(ver&&!json_object_is_type(ver,json_type_null)){bool match=false;for(int k=0;k<server.doc_count;k++)if(uri&&!strcmp(server.docs[k].uri,uri)&&server.docs[k].version==json_object_get_int(ver))match=true;if(!match)goto fail;}if(!rename_add(uri,member(j,"edits")))goto fail;}}else goto fail;if(!rename_count)goto fail;rename_review=true;return true;fail:rename_clear();return false;}
static void rename_apply(void){for(int i=0;i<rename_count;i++){Doc*d=NULL;for(int j=0;j<a.n;j++)if(a.d[j].id==rename_targets[i].id)d=&a.d[j];if(!d||d->generation!=rename_targets[i].generation){status("Rename review expired; request again");rename_clear();return;}}for(int i=0;i<rename_count;i++)for(int j=0;j<a.n;j++)if(a.d[j].id==rename_targets[i].id){Doc*d=&a.d[j];strcpy(d->code,rename_targets[i].after);d->dirty=true;d->revision++;d->generation++;}last_edit_ms=monotonic_ms();rename_clear();status("Rename applied to buffers; Save all to write to disk");}
static void language_dialogs(cui_ctx*ui){
 cui_dialog(ui,"Rename symbol",&rename_open,.width=480){cui_input(ui,"new-symbol",rename_name,sizeof rename_name,.placeholder="New identifier");cui_dialog_footer(ui){if(cui_button(ui,"Request rename")&&rename_name[0]){rename_open=false;language_request(5);}}}
 cui_dialog(ui,"Review workspace rename",&rename_review,.width=820){static int selected=0;static int change=-1;if(selected>=rename_count)selected=0;FOLIO_DIALOG_BODY(ui,"rename-review-body"){cui_secondary(ui,"Review all changed buffers. Nothing is written to disk automatically.");for(int i=0;i<rename_count;i++){Doc*d=NULL;for(int j=0;j<a.n;j++)if(a.d[j].id==rename_targets[i].id)d=&a.d[j];if(d){cui_push_id_int(ui,i);if(cui_list_item(ui,d->name,.selected=i==selected)){selected=i;change=-1;}cui_pop_id(ui);}}if(rename_count&&selected<rename_count){Doc*d=NULL;for(int j=0;j<a.n;j++)if(a.d[j].id==rename_targets[selected].id)d=&a.d[j];if(d)cui_diff_view(ui,"rename-diff",d->code,rename_targets[selected].after,.mode=CUI_DIFF_SPLIT,.height=300,.current=&change,.language=lang(d));}}cui_dialog_footer(ui){if(cui_button(ui,"Cancel",.icon=CUI_ICON_X))rename_clear();if(rename_count&&cui_button(ui,"Apply to open buffers"))rename_apply();}}

 cui_dialog(ui,"Language Intelligence",&intelligence_open,.width=520)FOLIO_DIALOG_BODY(ui,"intelligence-body"){bool before=lsp_enabled;cui_checkbox(ui,"Enable local language servers",&lsp_enabled);cui_checkbox(ui,"Semantic highlighting (advanced editor)",&semantic_enabled);if(lsp_enabled&&!before)snprintf(trusted_root,sizeof trusted_root,"%s",root);if(!lsp_enabled&&before)language_reset();cui_text(ui,server.error[0]?server.error:server.ready?"Connected":server.pid?"Initializing":"Not connected");cui_text(ui,server_tool[0]?server_tool:"Open a supported saved file");cui_secondary(ui,"Only enable in trusted workspaces. Servers run with your user permissions.");if(cui_button(ui,"Restart server")){language_reset();lsp_enabled=true;snprintf(trusted_root,sizeof trusted_root,"%s",root);}if(cui_button(ui,"Problems",.icon=CUI_ICON_LIST)){problems_open=true;intelligence_open=false;}}
 cui_dialog(ui,"Problems",&problems_open,.width=620){cui_textf(ui,"%d diagnostics in active document",server.count);cui_scroll(ui,.id="diagnostics",.gap=3){for(int i=0;i<server.count;i++){Diagnostic*d=&server.diag[i];char label[600];snprintf(label,sizeof label,"%s %d:%d  %s##%d",d->severity==1?"Error":d->severity==2?"Warning":"Info",d->line+1,d->col+1,d->text,i);if(cui_list_item(ui,label)){goto_line=d->line+1;problems_open=false;}}}}
 cui_dialog(ui,pending_kind==1?"Language completions":pending_kind==2?"Hover information":pending_kind==4?"Find references":pending_kind==5?"Rename result":"Go to definition",&lsp_result_open,.width=600){json_object*r=member(language_result,"result");if(member(language_result,"error"))cui_secondary(ui,"Server returned an error");else if(!r)cui_secondary(ui,"No result");else if(pending_kind==1){json_object*items=json_object_is_type(r,json_type_array)?r:member(r,"items");cui_scroll(ui,.id="lsp-completion",.gap=1){for(size_t i=0;items&&json_object_is_type(items,json_type_array)&&i<json_object_array_length(items)&&i<100;i++){json_object*it=json_object_array_get_idx(items,i);const char*label=jstr(it,"label");if(label){cui_push_id_int(ui,(int)i);if(cui_list_item(ui,label))completion_insert(it);cui_pop_id(ui);}}}}else if(pending_kind==5){cui_secondary(ui,"Rename edits can only target already-open documents. Open affected files and retry if needed.");if(cui_button(ui,"Review proposed edits")){if(rename_plan(r)){lsp_result_open=false;}else status("Rename cannot be applied: unsupported edits or a target is not open");}}else if(pending_kind==2){json_object*c=member(r,"contents");const char*str=c?json_object_get_string(c):NULL;cui_scroll(ui,.id="hover-text",.gap=4){cui_text(ui,str?str:"No hover information");}}else{if(json_object_is_type(r,json_type_array)){for(size_t i=0;i<json_object_array_length(r)&&i<30;i++){json_object*loc=json_object_array_get_idx(r,i);const char*u=jstr(loc,"uri");if(!u)u=jstr(loc,"targetUri");cui_push_id_int(ui,(int)i);if(cui_button(ui,u?u:"Definition"))definition_open(loc);cui_pop_id(ui);}}else if(cui_button(ui,"Open definition"))definition_open(r);}}
}
static void theme_dialog(cui_ctx*ui){cui_dialog(ui,"Color Themes",&theme_open,.width=460){FOLIO_DIALOG_BODY(ui,"theme-dialog-body"){cui_textf(ui,"Active: %s",theme.name);for(int i=0;i<FOLIO_THEME_BUILTIN_COUNT;i++){Theme t;theme_builtin(&t,i);if(cui_list_item(ui,t.name,.selected=!strcmp(theme.name,t.name)))choose_theme(ui,i);}}cui_dialog_footer(ui){if(cui_button(ui,"Import JSON")){theme_import=true;theme_open=false;}if(cui_button(ui,"Export JSON")){theme_export=true;theme_open=false;}}}
 if(cui_file_picker(ui,"theme-import",&theme_import,theme_io,sizeof theme_io,.filter="*.json;*.ftheme")){if(!theme_load(&theme,theme_io)){a.dark=theme.dark;cui_set_theme(ui,a.dark?CUI_THEME_DARK:CUI_THEME_LIGHT);persist_theme();status("Theme imported");}else status("Invalid theme JSON");}
 if(cui_file_picker(ui,"theme-export",&theme_export,theme_io,sizeof theme_io,.save=true,.name="folio-theme.json"))status(theme_save(&theme,theme_io)?"Theme export failed":"Theme exported");}
static Doc *doc_by_id(int id){for(int i=0;i<a.n;i++)if(a.d[i].id==id)return &a.d[i];return NULL;}
static void open_markdown(void){Doc*d=current();if(!d){status("Open a Markdown document first");return;}markdown_id=d->id;markdown_open=true;}
static void open_saved_diff(void){Doc*d=current();if(!d||!d->path[0]||read_text(d->path,diff_before,sizeof diff_before)){status("Cannot read saved file for comparison");return;}diff_id=d->id;diff_current=-1;diff_open=true;}
static void preview_select(int kind){if(preview_busy){status("Preview is still loading");return;}preview_kind=kind;preview_picker=true;}
static void git_file(bool stage){Doc*d=current();if(!d||!d->path[0]){status("Open a saved file first");return;}char *args[]={"git",stage?"add":"restore",stage?"--":"--staged",stage?d->path:"--",stage?NULL:d->path,NULL};run_job(args,root);}
static void graph_start(void){
 if(graph_job.pid&&folio_result_tag_matches(&graph_tag,graph_generation,root))return;
 if(graph_job.pid)job_stop(&graph_job);
 if(git_info.pid)job_stop(&git_info);
 git_info_busy=false;
 char *args[]={"git","--no-pager","log","--topo-order","--all","--format=%H%x09%P%x09%an%x09%ar%x09%D%x09%s","-n","100",NULL};
 graph_open=true;graph_selected=-1;snprintf(graph_root,sizeof graph_root,"%s",root);graph_error[0]=0;memset(&git_graph,0,sizeof git_graph);
 folio_result_tag_begin(&graph_tag,++graph_generation,root);
 graph_busy=job_start(&graph_job,root,args)==0;
 if(!graph_busy)snprintf(graph_error,sizeof graph_error,"Could not start git");
}
static void graph_tick(void){
 if(git_info_busy){job_poll(&git_info);if(!git_info.pid)git_info_busy=false;}
 if(graph_open&&strcmp(graph_root,root)){graph_start();git_panel_refresh();return;}
 if(!graph_busy)return;
 job_poll(&graph_job);
 if(!graph_job.pid){
  graph_busy=false;
  if(!folio_result_tag_matches(&graph_tag,graph_generation,root)){memset(&git_graph,0,sizeof git_graph);return;}
  if(graph_job.exit_code||git_graph_parse(&git_graph,graph_job.output))snprintf(graph_error,sizeof graph_error,"Git log failed or graph exceeds lane limits");
 }
}
/* ---------------------------------------------------------------------
 * Extensions (VS Code layout, 2.7)
 *
 * The Extensions view lives in the side bar like Explorer and Search: a
 * search box ("Search Extensions in Open VSX"), a filter menu and a "..."
 * menu, then collapsible INSTALLED and MARKETPLACE / POPULAR sections.
 * Clicking a row opens an extension editor tab in the editor area (icon,
 * name, publisher, installs, rating, actions, then Details / Features /
 * Changelog and an info column).  Layout data from VS Code's
 * extensionsViews / extensionsList / extensionEditor; see EXTENSIONS.md.
 *
 * Everything still goes through extensions/folio-ext.py, an optional
 * Python helper that only runs while an operation is in flight.  It prints
 * one record per line (a tag letter, then tab-separated fields), parsed
 * into the small fixed tables below.  Icons are decoded and downscaled to
 * the size they are drawn at, and released as soon as neither the view nor
 * the editor tab shows them, so nothing stays resident at idle.
 * ------------------------------------------------------------------- */
static bool ext_picker;static char ext_path[PATH],ext_query[128],ext_tool[PATH];
static Job ext_job;static char ext_action[32],ext_arg[PATH];static bool ext_loaded;
static char ext_command[256],ext_theme_file[PATH];static bool ext_trust;
typedef struct{char id[96],ver[24],name[72],desc[180],extra[48],publisher[64],rating[8],icon[320],date[16];bool installed;}ExtRow;
typedef struct{int index;char label[64];bool light;}ExtTheme;
typedef struct{char id[48],name[64],exts[96],state[16];}ExtLang;
typedef struct{char id[96],title[96];}ExtCmd;
typedef struct{
    char id[96],ver[24],name[72],desc[180],publisher[48],runtime[32],license[32];
    char icon[320],categories[160],readme[320],changelog[320];
    bool loaded,installed;
    int theme_n,lang_n,cmd_n;
    ExtTheme themes[16];ExtLang langs[16];ExtCmd cmds[24];
}ExtDetail;
/* Open VSX metadata for the extension in the editor tab (installed or not). */
typedef struct{
    char id[96],ver[24],name[72],desc[180],publisher[64],downloads[16],rating[8],reviews[12],date[16],license[48],categories[160],repo[200];
    char icon[320],readme[320],changelog[320];
    bool loaded,failed;
}ExtMarket;
static ExtRow ext_results[30],ext_rows[48],ext_popular[20];static int ext_result_n,ext_row_n,ext_popular_n;
static ExtDetail ext_detail;static ExtMarket ext_market;
static char ext_selected[96],ext_message[240],ext_searched_for[128];
static bool ext_message_error,ext_searched,ext_popular_requested;
static bool ext_section_installed=true,ext_section_market=true;
static double ext_query_edited;static bool ext_query_dirty;
static int ext_theme_index;static bool ext_theme_pending;
static struct{char action[32],arg[PATH];}ext_queue[4];static int ext_queue_n;
/* the extension editor tab */
static int ext_editor_tab_index; /* 0 Details, 1 Features, 2 Changelog */
static char *ext_doc_text;static char ext_doc_path[320];

static void ext_copy(char *dst,size_t cap,const char *src){snprintf(dst,cap,"%s",src?src:"");}
static int ext_split(char *line,char **f,int max){
    int n=0;char *p=line;
    while(n<max){f[n++]=p;char *t=strchr(p,'\t');if(!t)break;*t=0;p=t+1;}
    for(int i=n;i<max;i++)f[i]="";
    return n;
}
static void ext_set_message(const char *text,bool error){ext_copy(ext_message,sizeof ext_message,text);ext_message_error=error;}
static bool ext_known_installed(const char *id){
    for(int i=0;i<ext_row_n;i++)if(!strcasecmp(ext_rows[i].id,id))return true;
    return false;
}
static bool ext_busy_with(const char *action,const char *id){
    if(ext_job.pid&&!strcmp(ext_action,action)&&(!id||!strcasecmp(ext_arg,id)))return true;
    for(int i=0;i<ext_queue_n;i++)if(!strcmp(ext_queue[i].action,action)&&(!id||!strcasecmp(ext_queue[i].arg,id)))return true;
    return false;
}
static void ext_start(const char *action,const char *arg){
    char known[6144]="",dir[PATH]="";
    char *args[8]={"python3",ext_tool,(char*)action,(char*)arg,NULL};
    if(!strcmp(action,"languages")){
        if(syntax_custom_language_directory(dir,sizeof dir)||!ensure_directory(dir)){ext_set_message("Could not create the custom language folder",true);return;}
        syntax_builtin_extensions(known,sizeof known);
        args[4]=dir;args[5]="--known";args[6]=known;args[7]=NULL;
    }
    if(job_start(&ext_job,root,args)){ext_set_message("Could not start the extension helper (python3)",true);return;}
    ext_copy(ext_action,sizeof ext_action,action);ext_copy(ext_arg,sizeof ext_arg,arg);
}
static void ext_request(const char *action,const char *arg){
    if(!ext_tool[0]){ext_set_message("Extension helper not found. Reinstall Folio or run it from the source build.",true);return;}
    if(ext_job.pid){
        if(ext_queue_n<(int)(sizeof ext_queue/sizeof ext_queue[0])){
            ext_copy(ext_queue[ext_queue_n].action,sizeof ext_queue[0].action,action);
            ext_copy(ext_queue[ext_queue_n].arg,sizeof ext_queue[0].arg,arg);ext_queue_n++;
        }
        return;
    }
    ext_start(action,arg);
}
static void ext_select(const char *id){
    if(!id||!id[0])return;
    ext_copy(ext_selected,sizeof ext_selected,id);
    if(strcasecmp(ext_detail.id,id)){memset(&ext_detail,0,sizeof ext_detail);ext_copy(ext_detail.id,sizeof ext_detail.id,id);}
    ext_command[0]=0;ext_trust=false;
    if(ext_known_installed(id))ext_request("details",id);
}
/* The custom-language file folio-ext.py writes for one contributed language. */
static bool ext_language_file_exists(const char *ext_id,const char *lang_id){
    char dir[PATH],safe[64],path[PATH];size_t k=0;
    if(syntax_custom_language_directory(dir,sizeof dir))return false;
    for(const char *p=lang_id;*p&&k+1<sizeof safe;p++)safe[k++]=(isalnum((unsigned char)*p)||strchr("_+#.-",*p))?*p:'-';
    safe[k]=0;
    char lower[96];k=0;for(const char *p=ext_id;*p&&k+1<sizeof lower;p++)lower[k++]=(char)tolower((unsigned char)*p);lower[k]=0;
    if(snprintf(path,sizeof path,"%s/ext-%s--%s.json",dir,lower,safe)>=(int)sizeof path)return false;
    return access(path,R_OK)==0;
}
static void ext_language_state(ExtLang *l){
    if(ext_language_file_exists(ext_detail.id,l->id)){ext_copy(l->state,sizeof l->state,"enabled");return;}
    char first[64]="x.";size_t n=strcspn(l->exts," ");
    const char *e=l->exts;if(*e=='.'){e++;n--;}
    if(n&&n<sizeof first-3){memcpy(first+2,e,n);first[2+n]=0;
        int m=syntax_detect_language(first,NULL);
        if(m>=0&&!syntax_language_is_custom(m)&&strcmp(syntax_language_id(m),"generic")){ext_copy(l->state,sizeof l->state,"built in");return;}}
    ext_copy(l->state,sizeof l->state,"off");
}
static void ext_remove_language_files(const char *ext_id){
    char dir[PATH],prefix[128],lower[96];size_t k=0;
    if(syntax_custom_language_directory(dir,sizeof dir))return;
    for(const char *p=ext_id;*p&&k+1<sizeof lower;p++)lower[k++]=(char)tolower((unsigned char)*p);
    lower[k]=0;
    snprintf(prefix,sizeof prefix,"ext-%s--",lower);
    DIR *d=opendir(dir);if(!d)return;struct dirent *e;
    while((e=readdir(d))){if(!strncmp(e->d_name,prefix,strlen(prefix))){char path[PATH];if(snprintf(path,sizeof path,"%s/%s",dir,e->d_name)<(int)sizeof path)unlink(path);}}
    closedir(d);
}
static void ext_parse_row(ExtRow *r,char **f){
    memset(r,0,sizeof *r);
    ext_copy(r->id,sizeof r->id,f[0]);ext_copy(r->ver,sizeof r->ver,f[1]);ext_copy(r->name,sizeof r->name,f[2]);ext_copy(r->desc,sizeof r->desc,f[3]);
    ext_format_count(atol(f[4]),r->extra,sizeof r->extra);
    r->installed=!strcmp(f[5],"installed");
    ext_copy(r->publisher,sizeof r->publisher,f[6]);ext_copy(r->rating,sizeof r->rating,f[7]);
    ext_copy(r->icon,sizeof r->icon,f[8]);ext_copy(r->date,sizeof r->date,f[9]);
}
/* Every line that is not a record is a message from the helper; the last
 * one is what the user sees (Python's error text on failure). */
static void ext_parse(void){
    bool search=!strcmp(ext_action,"records-search"),popular=!strcmp(ext_action,"records-popular"),list=!strcmp(ext_action,"ls"),details=!strcmp(ext_action,"details"),langs=!strcmp(ext_action,"languages"),market=!strcmp(ext_action,"market-details");
    if(search)ext_result_n=0;
    if(popular)ext_popular_n=0;
    if(list)ext_row_n=0;
    if(details){char keep[96];ext_copy(keep,sizeof keep,ext_detail.id);memset(&ext_detail,0,sizeof ext_detail);ext_copy(ext_detail.id,sizeof ext_detail.id,keep);}
    if(market&&!ext_job.exit_code){char keep[96];ext_copy(keep,sizeof keep,ext_market.id);memset(&ext_market,0,sizeof ext_market);ext_copy(ext_market.id,sizeof ext_market.id,keep);}
    char last[240]="";
    char *p=ext_job.output;
    while(*p){
        char *end=strchr(p,'\n');size_t n=end?(size_t)(end-p):strlen(p);
        char line[2048];if(n>=sizeof line)n=sizeof line-1;memcpy(line,p,n);line[n]=0;
        if(n&&line[n-1]=='\r')line[--n]=0;
        char *f[12];
        if(n>2&&line[1]=='\t'){
            char tag=line[0];ext_split(line+2,f,12);
            if(tag=='R'&&search&&ext_result_n<(int)(sizeof ext_results/sizeof ext_results[0]))ext_parse_row(&ext_results[ext_result_n++],f);
            else if(tag=='R'&&popular&&ext_popular_n<(int)(sizeof ext_popular/sizeof ext_popular[0]))ext_parse_row(&ext_popular[ext_popular_n++],f);
            else if(tag=='I'&&ext_row_n<(int)(sizeof ext_rows/sizeof ext_rows[0])){
                ExtRow *r=&ext_rows[ext_row_n++];memset(r,0,sizeof *r);r->installed=true;
                ext_copy(r->id,sizeof r->id,f[0]);ext_copy(r->ver,sizeof r->ver,f[1]);ext_copy(r->name,sizeof r->name,f[2]);ext_copy(r->desc,sizeof r->desc,f[3]);ext_copy(r->extra,sizeof r->extra,f[4]);
                ext_copy(r->publisher,sizeof r->publisher,f[5]);ext_copy(r->icon,sizeof r->icon,f[6]);
            }else if(tag=='D'&&details){
                ExtDetail *d=&ext_detail;d->loaded=d->installed=true;
                ext_copy(d->id,sizeof d->id,f[0]);ext_copy(d->ver,sizeof d->ver,f[1]);ext_copy(d->name,sizeof d->name,f[2]);ext_copy(d->desc,sizeof d->desc,f[3]);
                ext_copy(d->publisher,sizeof d->publisher,f[4]);ext_copy(d->runtime,sizeof d->runtime,f[5]);ext_copy(d->license,sizeof d->license,f[6]);
                ext_copy(d->icon,sizeof d->icon,f[7]);ext_copy(d->categories,sizeof d->categories,f[8]);ext_copy(d->readme,sizeof d->readme,f[9]);ext_copy(d->changelog,sizeof d->changelog,f[10]);
            }else if(tag=='T'&&details&&ext_detail.theme_n<16){
                ExtTheme *t=&ext_detail.themes[ext_detail.theme_n++];t->index=atoi(f[0]);ext_copy(t->label,sizeof t->label,f[1]);t->light=!strcmp(f[2],"Light");
            }else if(tag=='L'&&details&&ext_detail.lang_n<16){
                ExtLang *l=&ext_detail.langs[ext_detail.lang_n++];ext_copy(l->id,sizeof l->id,f[0]);ext_copy(l->name,sizeof l->name,f[1]);ext_copy(l->exts,sizeof l->exts,f[2]);ext_language_state(l);
            }else if(tag=='L'&&langs){
                for(int i=0;i<ext_detail.lang_n;i++)if(!strcmp(ext_detail.langs[i].id,f[0]))ext_copy(ext_detail.langs[i].state,sizeof ext_detail.langs[i].state,!strcmp(f[1],"enabled")?"enabled":!strcmp(f[1],"built in")?"built in":"off");
            }else if(tag=='C'&&details&&ext_detail.cmd_n<24){
                ExtCmd *c=&ext_detail.cmds[ext_detail.cmd_n++];ext_copy(c->id,sizeof c->id,f[0]);ext_copy(c->title,sizeof c->title,f[1][0]?f[1]:f[0]);
            }else if(tag=='M'&&market){
                ExtMarket *m=&ext_market;m->loaded=true;
                ext_copy(m->id,sizeof m->id,f[0]);ext_copy(m->ver,sizeof m->ver,f[1]);ext_copy(m->name,sizeof m->name,f[2]);ext_copy(m->desc,sizeof m->desc,f[3]);
                ext_copy(m->publisher,sizeof m->publisher,f[4]);ext_format_count(atol(f[5]),m->downloads,sizeof m->downloads);ext_copy(m->rating,sizeof m->rating,f[6]);
                ext_copy(m->reviews,sizeof m->reviews,f[7]);ext_copy(m->date,sizeof m->date,f[8]);ext_copy(m->license,sizeof m->license,f[9]);
                ext_copy(m->categories,sizeof m->categories,f[10]);ext_copy(m->repo,sizeof m->repo,f[11]);
            }else if(tag=='F'&&market){
                if(!strcmp(f[0],"icon"))ext_copy(ext_market.icon,sizeof ext_market.icon,f[1]);
                else if(!strcmp(f[0],"readme"))ext_copy(ext_market.readme,sizeof ext_market.readme,f[1]);
                else if(!strcmp(f[0],"changelog"))ext_copy(ext_market.changelog,sizeof ext_market.changelog,f[1]);
            }
        }else if(n){
            const char *t=line;if(!strncmp(t,"Traceback",9))t="The extension helper failed unexpectedly";
            ext_copy(last,sizeof last,t);
        }
        if(!end)break;p=end+1;
    }
    for(int i=0;i<ext_result_n;i++)if(ext_known_installed(ext_results[i].id))ext_results[i].installed=true;
    for(int i=0;i<ext_popular_n;i++)if(ext_known_installed(ext_popular[i].id))ext_popular[i].installed=true;
    if(market&&ext_job.exit_code){ext_market.failed=true;return;} /* offline: the tab shows what is installed */
    if(popular&&ext_job.exit_code){ext_set_message(last[0]?last:"Could not reach Open VSX",true);return;}
    if(ext_job.exit_code){ext_set_message(last[0]?last:"The extension operation failed",true);return;}
    if(!strcmp(ext_action,"download")||!strcmp(ext_action,"install")){
        /* "Installed publisher.name (not executed)" */
        char id[96]="";const char *q=strstr(ext_job.output,"Installed ");
        if(q){q+=10;size_t k=strcspn(q," \n");if(k&&k<sizeof id){memcpy(id,q,k);id[k]=0;}}
        char msg[200];snprintf(msg,sizeof msg,"Installed %s. Nothing from it runs until you ask.",id[0]?id:"the extension");ext_set_message(msg,false);
        ext_request("ls",NULL);
        if(id[0]){ext_copy(ext_selected,sizeof ext_selected,id);ext_copy(ext_detail.id,sizeof ext_detail.id,id);ext_request("languages",id);ext_request("details",id);}
    }else if(!strcmp(ext_action,"remove")){
        ext_remove_language_files(ext_arg);reload_custom_languages(false);
        char msg[200];snprintf(msg,sizeof msg,"Uninstalled %s",ext_arg);ext_set_message(msg,false);
        if(!strcasecmp(ext_detail.id,ext_arg)){ext_detail.installed=false;ext_detail.loaded=false;ext_detail.theme_n=ext_detail.lang_n=ext_detail.cmd_n=0;}
        for(int i=0;i<ext_result_n;i++)if(!strcasecmp(ext_results[i].id,ext_arg))ext_results[i].installed=false;
        for(int i=0;i<ext_popular_n;i++)if(!strcasecmp(ext_popular[i].id,ext_arg))ext_popular[i].installed=false;
        ext_request("ls",NULL);
    }else if(langs){
        reload_custom_languages(false);
        int on=0;for(int i=0;i<ext_detail.lang_n;i++)if(!strcmp(ext_detail.langs[i].state,"enabled"))on++;
        if(on){char msg[200];snprintf(msg,sizeof msg,"Highlighting turned on for %d language%s from this extension",on,on==1?"":"s");ext_set_message(msg,false);}
    }else if(!strcmp(ext_action,"run")){
        ext_set_message(last[0]?last:"Command finished",false);
    }else if(search){
        ext_searched=true;if(!ext_message_error)ext_message[0]=0;else ext_message[0]=0;
    }else if(details||list){
        if(ext_message_error)ext_message[0]=0;
    }
}
static void ext_extra(bool run){
    if(!ext_tool[0]||ext_job.pid||!ext_selected[0])return;
    if(run){if(!ext_trust||!ext_command[0])return;char *args[]={"python3",ext_tool,"run",ext_selected,ext_command,"--trust",NULL};if(!job_start(&ext_job,root,args)){strcpy(ext_action,"run");ext_copy(ext_arg,sizeof ext_arg,ext_selected);ext_trust=false;}}
    else {char tmp[]="/tmp/folio-theme-XXXXXX";int fd=mkstemp(tmp);if(fd<0){ext_set_message("Cannot create a temporary theme file",true);return;}close(fd);strcpy(ext_theme_file,tmp);char index[16];snprintf(index,sizeof index,"%d",ext_theme_index);char *args[]={"python3",ext_tool,"theme",ext_selected,index,ext_theme_file,NULL};if(!job_start(&ext_job,root,args)){strcpy(ext_action,"theme");ext_copy(ext_arg,sizeof ext_arg,ext_selected);}else {unlink(ext_theme_file);ext_theme_file[0]=0;}}
}
static void ext_open_editor(const char *id,int tab);
/* "Set Color Theme": one theme applies at once; several open the
 * extension's Features tab, which lists each with its own Apply. */
static void ext_theme_from_details(void){
    ext_theme_pending=false;
    if(ext_detail.theme_n==1){ext_theme_index=ext_detail.themes[0].index;ext_extra(false);}
    else if(ext_detail.theme_n>1)ext_open_editor(ext_detail.id,1);
}
static void ext_set_color_theme(const char *id){
    if(!strcasecmp(ext_detail.id,id)&&ext_detail.loaded&&!ext_job.pid){ext_copy(ext_selected,sizeof ext_selected,id);ext_theme_from_details();return;}
    ext_select(id);ext_theme_pending=true;
}
static void ext_tick(cui_ctx *ui){
    bool running=ext_job.pid>0;job_poll(&ext_job);if(!running||ext_job.pid)return;
    if(!strcmp(ext_action,"theme")){
        if(!ext_job.exit_code&&!theme_load(&theme,ext_theme_file)){a.dark=theme.dark;cui_set_theme(ui,a.dark?CUI_THEME_DARK:CUI_THEME_LIGHT);persist_theme();char msg[200];snprintf(msg,sizeof msg,"Applied the %s color theme",theme.name);ext_set_message(msg,false);status("Extension theme applied");}
        else ext_set_message("This theme could not be converted",true);
        unlink(ext_theme_file);ext_theme_file[0]=0;
    }else ext_parse();
    if(!ext_job.pid)ext_action[0]=0;
    if(ext_queue_n&&!ext_job.pid){char action[32],arg[PATH];ext_copy(action,sizeof action,ext_queue[0].action);ext_copy(arg,sizeof arg,ext_queue[0].arg);
        memmove(ext_queue,ext_queue+1,sizeof ext_queue[0]*(size_t)(--ext_queue_n));ext_start(action,arg[0]?arg:NULL);}
    if(ext_theme_pending&&!ext_job.pid&&ext_detail.loaded&&!strcasecmp(ext_detail.id,ext_selected))ext_theme_from_details();
}
static void extensions_ui(cui_ctx*ui){if(cui_file_picker(ui,"extension-file",&ext_picker,ext_path,sizeof ext_path,.filter="*.vsix"))ext_request("install",ext_path);}

/* ---- icons ------------------------------------------------------------
 * PNG/JPEG decoded with CUI's bundled stb_image (cui__png_decode, the
 * decoder CUI uses for emoji; no second copy is linked), scaled down to the
 * drawn size times the display scale, kept while drawn and destroyed on the
 * first frame nothing draws them. */
unsigned char *cui__png_decode(const unsigned char *data,int len,int *w,int *h);
void cui__png_free(unsigned char *px);
typedef struct{char path[320];int size;cui_texture tex;bool failed;unsigned long used;}ExtIcon;
static ExtIcon ext_icons[64];static unsigned long ext_icon_frame;static int ext_icon_budget;
static bool ext_view_drawn,ext_view_resident;
static void ext_release_view(void);
/* cmake/patch-cui-editor.cmake adds this to CUI. Weak, so a CUI checkout
 * built before that patch still links (the buffers then trim on CUI's own
 * 600-frame schedule). */
#if defined(__GNUC__) && !defined(_WIN32)
#define FOLIO_CUI_TRIM 1
void cui_trim_frame_buffers(cui_ctx *ui) __attribute__((weak));
#else
#define FOLIO_CUI_TRIM 0
#endif
static cui_texture ext_icon(cui_ctx *ui,const char *path,float points){
    if(!path||!path[0])return 0;
    float scale=cui_dpi_scale(ui);if(scale<1)scale=1;if(scale>2)scale=2;
    int size=(int)(points*scale+.5f);
    ExtIcon *slot=NULL,*oldest=NULL;
    for(int i=0;i<(int)(sizeof ext_icons/sizeof ext_icons[0]);i++){
        ExtIcon *e=&ext_icons[i];
        if(e->path[0]&&e->size==size&&!strcmp(e->path,path)){e->used=ext_icon_frame;return e->failed?0:e->tex;}
        if(!e->path[0]&&!slot)slot=e;
        if(e->path[0]&&e->used!=ext_icon_frame&&(!oldest||e->used<oldest->used))oldest=e;
    }
    if(ext_icon_budget<=0){cui_request_redraw(ui);return 0;} /* a few per frame keeps scrolling smooth */
    if(!slot&&oldest){if(oldest->tex)cui_image_destroy(ui,oldest->tex);memset(oldest,0,sizeof *oldest);slot=oldest;}
    if(!slot)return 0;
    ext_icon_budget--;
    ext_copy(slot->path,sizeof slot->path,path);slot->size=size;slot->used=ext_icon_frame;slot->tex=0;slot->failed=true;
    FILE *f=fopen(path,"rb");if(!f)return 0;
    /* heap, not a static buffer, so closing the view gives the pages back */
    enum{EXT_ICON_MAX_BYTES=768*1024};
    unsigned char *data=malloc(EXT_ICON_MAX_BYTES);if(!data){fclose(f);return 0;}
    size_t len=fread(data,1,EXT_ICON_MAX_BYTES,f);bool whole=feof(f)!=0;fclose(f);
    if(!len||!whole){free(data);return 0;}
    int w=0,h=0;unsigned char *px=cui__png_decode(data,(int)len,&w,&h);free(data);
    if(!px)return 0;
    unsigned char *small=malloc((size_t)size*(size_t)size*4);
    if(small&&!ext_icon_scale(px,w,h,small,size)){slot->tex=cui_image_create(ui,size,size,small);slot->failed=slot->tex==0;}
    free(small);cui__png_free(px);
    return slot->tex;
}
static void ext_icons_end_frame(cui_ctx *ui){
    int freed=0,live=0;
    for(int i=0;i<(int)(sizeof ext_icons/sizeof ext_icons[0]);i++){
        ExtIcon *e=&ext_icons[i];
        if(e->path[0]&&e->used!=ext_icon_frame){if(e->tex)cui_image_destroy(ui,e->tex);memset(e,0,sizeof *e);freed++;}
        else if(e->path[0])live++;
    }
    /* The view was closed: drop its tables and job output, then hand the
     * decoded icons' pages back to the OS. A running helper finishes first.
     * CUI's draw list, node array, frame arena and glyph atlas grew for the
     * view; ask CUI to size them by what the next frame draws (two more
     * frames are drawn for that: the buffers trim in the first, the atlas
     * in the second) and trim the heap after them, since an idle editor
     * draws none. */
    static int trim_frames;
    if(trim_frames&&!--trim_frames)freed++;else if(trim_frames)cui_request_redraw(ui);
    if(ext_view_resident&&!ext_view_drawn&&!ext_editor_open&&!ext_job.pid&&!ext_queue_n){
        ext_release_view();freed++;
#if FOLIO_CUI_TRIM
        if(cui_trim_frame_buffers){cui_trim_frame_buffers(ui);trim_frames=2;cui_request_redraw(ui);}
#endif
    }
    if(freed&&!live)release_memory();
    ext_view_drawn=false;
    ext_icon_frame++;ext_icon_budget=3;
}
static const char *ext_icon_for(const char *kinds){
    if(strstr(kinds,"Themes"))return CUI_ICON_PALETTE;
    if(strstr(kinds,"Languages"))return CUI_ICON_TYPE;
    if(strstr(kinds,"Commands")||strstr(kinds,"JS"))return CUI_ICON_TERMINAL;
    return CUI_ICON_PACKAGE;
}
/* the extension's icon, or a tinted tile with a glyph when there is none */
static void ext_icon_tile(cui_ctx *ui,const char *path,const char *glyph,float points){
    cui_texture t=ext_icon(ui,path,points);
    if(t){cui_image(ui,t,.width=CUI_PX(points),.height=CUI_PX(points),.radius=points>60?8:4);return;}
    cui_box(ui,.width=CUI_PX(points),.height=CUI_PX(points),.radius=points>60?12:6,.bg=CUI_RGB(theme_tint(&theme,TH_RAISED,0.18f)),.align=CUI_ALIGN_CENTER,.justify=CUI_JUSTIFY_CENTER){
        cui_text(ui,glyph,.font=CUI_FONT_ICONS,.size=points*.48f,.color=CUI_COLOR_ACCENT,.align=CUI_TEXT_CENTER);
    }
}

/* ---- small canvas controls shared by the list and the editor ---------- */
/* VS Code's list rows use compact 22 px buttons; CUI's smallest is ~30 px,
 * so the row buttons are drawn here (hover, focus ring, Enter/Space). */
typedef struct{char label[32];bool primary,hot,focus,disabled;}ExtPill;
static uint32_t ext_on_accent(void){uint32_t c=theme.c[TH_ACCENT];float l=.299f*((c>>16)&255)+.587f*((c>>8)&255)+.114f*(c&255);return l>160?0x111111:0xffffff;}
static void paint_ext_pill(cui_ctx*ui,cui_rect r,void*user){ExtPill*p=user;cui_corners rad=CUI_CORNERS(4);
    uint32_t fill=p->primary?theme.c[TH_ACCENT]:theme_tint(&theme,TH_RAISED,0.10f);
    if(p->hot&&!p->disabled)fill=p->primary?theme_mix(theme.c[TH_ACCENT],0xffffff,0.12f):theme.c[TH_HOVER];
    cui_draw_rect_border(ui,r,rad,cui_alpha(CUI_RGB(fill),p->disabled?.55f:1),CUI_RGB(p->primary?theme.c[TH_ACCENT]:theme.c[TH_BORDER]),1);
    if(p->focus)cui_draw_rect_border(ui,(cui_rect){r.x-2,r.y-2,r.w+4,r.h+4},CUI_CORNERS(6),cui_alpha(CUI_RGB(0),0),CUI_RGB(theme.c[TH_ACCENT]),2);
    cui_text_metrics m=cui_measure_text(ui,CUI_FONT_MEDIUM,11.5f,p->label,-1);
    cui_draw_text(ui,CUI_FONT_MEDIUM,11.5f,(cui_vec2){r.x+(r.w-m.width)/2,r.y+(r.h-m.height)/2},cui_alpha(CUI_RGB(p->primary?ext_on_accent():theme.c[TH_FG]),p->disabled?.7f:1),p->label,-1);}
static bool ext_pill(cui_ctx*ui,const char *id,const char *label,bool primary,bool disabled,const char *tip){
    cui_push_id(ui,id);bool *hot=cui_state(ui,cui_make_id(ui,"hot"),sizeof(bool));
    ExtPill p;memset(&p,0,sizeof p);ext_copy(p.label,sizeof p.label,label);p.primary=primary;p.hot=*hot;p.disabled=disabled;p.focus=cui_focused_id(ui)==cui_make_id(ui,"pill");
    float w=cui_measure_text(ui,CUI_FONT_MEDIUM,11.5f,label,-1).width+16;
    cui_canvas_opts o={.focusable=!disabled};cui_canvas_result r=cui_canvas_ex(ui,"pill",CUI_PX(w),CUI_PX(22),paint_ext_pill,&p,sizeof p,&o);
    *hot=r.hovered;if(tip)cui_tooltip(ui,tip);cui_pop_id(ui);return r.clicked&&!disabled;}
/* Row / section-header background: hover wash and the selected tint. */
typedef struct{bool selected,hot,focus;float radius;}ExtRowPaint;
static void paint_ext_row(cui_ctx*ui,cui_rect r,void*user){ExtRowPaint*p=user;cui_corners rad=CUI_CORNERS(p->radius);
    if(p->selected)cui_draw_rect(ui,r,rad,CUI_RGB(theme_tint(&theme,TH_SIDE,0.20f)));
    else if(p->hot)cui_draw_rect(ui,r,rad,CUI_RGB(theme.c[TH_HOVER]));
    if(p->focus)cui_draw_rect_border(ui,r,rad,cui_alpha(CUI_RGB(0),0),CUI_RGB(theme.c[TH_ACCENT]),1.5f);}
static cui_canvas_result ext_row_bg(cui_ctx*ui,bool selected,float radius){
    bool *hot=cui_state(ui,cui_make_id(ui,"row-hot"),sizeof(bool));
    ExtRowPaint p={selected,*hot,cui_focused_id(ui)==cui_make_id(ui,"row-bg"),radius};
    cui_canvas_opts o={.focusable=true};cui_canvas_result r=cui_canvas_ex(ui,"row-bg",CUI_FILL,CUI_FILL,paint_ext_row,&p,sizeof p,&o);
    *hot=r.hovered;return r;}

/* ---- side bar ---------------------------------------------------------- */
static bool ext_query_is(const char *word){return !strncasecmp(ext_query,word,strlen(word));}
static bool ext_query_market(void){return ext_query[0]&&!ext_query_is("@installed")&&!ext_query_is("@popular");}
static void ext_run_search(void){
    if(!ext_query_market())return;
    ext_copy(ext_searched_for,sizeof ext_searched_for,ext_query);ext_result_n=0;ext_searched=false;ext_query_dirty=false;
    ext_request("records-search",ext_query);
}
static bool ext_matches_query(const ExtRow *r){
    if(!ext_query[0]||ext_query[0]=='@')return true;
    return set_ci_contains(r->name,ext_query)||set_ci_contains(r->id,ext_query)||set_ci_contains(r->desc,ext_query)||set_ci_contains(r->publisher,ext_query);
}
/* Collapsible section header: chevron, UPPERCASE title, count badge. */
static void ext_section(cui_ctx*ui,const char *id,const char *title,int count,bool *open,bool busy){
    cui_push_id(ui,id);
    cui_box(ui,.dir=CUI_STACK,.width=CUI_FILL){
        cui_canvas_result r=ext_row_bg(ui,false,FOLIO_UI_RADIUS_SMALL);
        if(r.clicked)*open=!*open;
        cui_row(ui,.width=CUI_FILL,.pad_x=4,.pad_y=5,.gap=4,.align=CUI_ALIGN_CENTER){
            cui_icon(ui,*open?CUI_ICON_CHEVRON_DOWN:CUI_ICON_CHEVRON_RIGHT,14,CUI_COLOR_TEXT_SECONDARY);
            cui_text(ui,title,.font=CUI_FONT_MEDIUM,.size=FOLIO_TYPE_CAPTION,.color=CUI_COLOR_TEXT_SECONDARY,.nowrap=true,.width=CUI_FILL);
            if(busy)cui_spinner(ui,12);
            if(count>=0){char n[16];snprintf(n,sizeof n,"%d",count);cui_badge(ui,n,.size=CUI_SIZE_SM);}
        }
    }
    cui_pop_id(ui);
}
static void ext_install(const char *id){ext_request("download",id);}
/* One extension row, after VS Code's extensionsList renderer: 42 px icon;
 * name and version, with install count and rating at the right of the
 * first line; description; publisher and the row's actions. */
static void ext_list_row(cui_ctx*ui,const ExtRow *r,bool market){
    bool installed=r->installed||ext_known_installed(r->id);
    const ExtRow *local=NULL;for(int i=0;i<ext_row_n;i++)if(!strcasecmp(ext_rows[i].id,r->id))local=&ext_rows[i];
    bool themes=local&&strstr(local->extra,"Themes");
    bool selected=ext_editor_open&&ext_editor_active&&!strcasecmp(ext_selected,r->id);
    bool installing=ext_busy_with("download",r->id),removing=ext_busy_with("remove",r->id);
    const char *icon_path=r->icon[0]?r->icon:local?local->icon:"";
    cui_push_id(ui,r->id);
    cui_box(ui,.dir=CUI_STACK,.width=CUI_FILL){
        cui_canvas_result bg=ext_row_bg(ui,selected,FOLIO_UI_RADIUS_ROW);
        if(bg.clicked)ext_open_editor(r->id,0);
        cui_row(ui,.width=CUI_FILL,.pad_x=8,.pad_y=7,.gap=10,.align=CUI_ALIGN_START){
            cui_column(ui,.pad_top=2){ext_icon_tile(ui,icon_path,market?CUI_ICON_PACKAGE:ext_icon_for(r->extra),42);}
            cui_column(ui,.width=CUI_FILL,.gap=2){
                cui_row(ui,.width=CUI_FILL,.gap=6,.align=CUI_ALIGN_CENTER){
                    cui_text(ui,r->name[0]?r->name:r->id,.font=CUI_FONT_MEDIUM,.size=13,.nowrap=true,.width=CUI_FILL);
                    if(market&&r->extra[0]){
                        cui_row(ui,.gap=2,.align=CUI_ALIGN_CENTER){cui_icon(ui,CUI_ICON_DOWNLOAD,11,CUI_COLOR_TEXT_MUTED);cui_text(ui,r->extra,.size=11.5f,.color=CUI_COLOR_TEXT_SECONDARY,.nowrap=true);}
                        cui_tooltip(ui,"Downloads on Open VSX");
                    }
                    if(market&&r->rating[0]){cui_row(ui,.gap=2,.align=CUI_ALIGN_CENTER){cui_icon(ui,CUI_ICON_STAR,11,CUI_RGB(0xE2B340));cui_text(ui,r->rating,.size=11.5f,.color=CUI_COLOR_TEXT_SECONDARY,.nowrap=true);}cui_tooltip(ui,"Average rating on Open VSX");}
                    if(!market&&r->ver[0]){char v[32];snprintf(v,sizeof v,"v%s",r->ver);cui_text(ui,v,.size=11.5f,.color=CUI_COLOR_TEXT_MUTED,.nowrap=true);}
                }
                cui_text(ui,r->desc[0]?r->desc:" ",.size=12,.color=CUI_COLOR_TEXT_SECONDARY,.nowrap=true,.width=CUI_FILL);
                cui_row(ui,.width=CUI_FILL,.gap=6,.align=CUI_ALIGN_CENTER,.pad_top=1){
                    cui_text(ui,r->publisher[0]?r->publisher:r->id,.size=12,.color=CUI_COLOR_TEXT_MUTED,.nowrap=true,.width=CUI_FILL);
                    if(!installed){
                        if(installing)cui_spinner(ui,14);
                        if(ext_pill(ui,"install",installing?"Installing":"Install",true,installing,"Download from Open VSX, check its SHA-256 and unpack it. Nothing runs."))ext_install(r->id);
                    }else{
                        if(themes&&ext_pill(ui,"theme","Set Theme",false,ext_job.pid>0,"Set Color Theme: apply a color theme from this extension"))ext_set_color_theme(r->id);
                        if(removing)cui_spinner(ui,14);
                        cui_menu(ui,"Manage",.icon=CUI_ICON_SETTINGS,.icon_only=true,.variant=CUI_BUTTON_GHOST){
                            if(cui_menu_item(ui,"Open",.icon=CUI_ICON_PACKAGE))ext_open_editor(r->id,0);
                            if(themes&&cui_menu_item(ui,"Set Color Theme",.icon=CUI_ICON_PALETTE,.disabled=ext_job.pid>0))ext_set_color_theme(r->id);
                            if(cui_menu_item(ui,"Copy Extension ID",.icon=CUI_ICON_COPY))cui_set_clipboard_text(ui,r->id);
                            cui_menu_separator(ui);
                            if(cui_menu_item(ui,"Uninstall",.icon=CUI_ICON_TRASH_2,.danger=true,.disabled=removing))ext_request("remove",r->id);
                        }
                    }
                }
            }
        }
    }
    cui_pop_id(ui);
}
static void ext_list_message(cui_ctx*ui,const char *text,bool spinner){
    cui_row(ui,.width=CUI_FILL,.pad_x=12,.pad_y=8,.gap=8,.align=CUI_ALIGN_CENTER){
        if(spinner)cui_spinner(ui,14);
        cui_text(ui,text,.size=12,.color=CUI_COLOR_TEXT_SECONDARY,.width=CUI_FILL);
    }
}
static void extensions_sidebar(cui_ctx*ui){
    ext_view_drawn=ext_view_resident=true;
    if(!ext_loaded){ext_loaded=true;ext_request("ls",NULL);}
    bool tiny=responsive_tiny();
    cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.bg=CUI_COLOR_SURFACE_MUTED,.pad=tiny?6:10,.gap=6){
        cui_row(ui,.pad_x=tiny?2:6,.pad_y=4,.gap=2,.align=CUI_ALIGN_CENTER){
            cui_text(ui,"Extensions",.size=FOLIO_TYPE_TITLE+1,.font=CUI_FONT_MEDIUM,.width=CUI_FILL,.nowrap=true);
            cui_menu(ui,"Filter Extensions",.icon=CUI_ICON_FILTER,.icon_only=true,.variant=CUI_BUTTON_GHOST){
                cui_menu_label(ui,"Show");
                if(cui_menu_item(ui,"Installed",.checked=ext_query_is("@installed")))ext_copy(ext_query,sizeof ext_query,"@installed");
                if(cui_menu_item(ui,"Popular",.checked=ext_query_is("@popular")))ext_copy(ext_query,sizeof ext_query,"@popular");
                cui_menu_label(ui,"Category");
                if(cui_menu_item(ui,"Themes",.checked=ext_query_is("@category:\"Themes\""))){ext_copy(ext_query,sizeof ext_query,"@category:\"Themes\" ");ext_run_search();}
                if(cui_menu_item(ui,"Programming Languages",.checked=ext_query_is("@category:\"Programming Languages\""))){ext_copy(ext_query,sizeof ext_query,"@category:\"Programming Languages\" ");ext_run_search();}
                if(cui_menu_item(ui,"Snippets",.checked=ext_query_is("@category:\"Snippets\""))){ext_copy(ext_query,sizeof ext_query,"@category:\"Snippets\" ");ext_run_search();}
            }
            if(cui_icon_button(ui,CUI_ICON_REFRESH_CW,.tooltip="Refresh",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST)){ext_request("ls",NULL);if(ext_query_market())ext_run_search();else{ext_popular_requested=false;}}
            if(ext_query[0]&&cui_icon_button(ui,CUI_ICON_X,.tooltip="Clear Extensions Search Results",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST)){ext_query[0]=0;ext_result_n=0;ext_searched=false;ext_query_dirty=false;}
            cui_menu(ui,"Views and More Actions",.icon=CUI_ICON_ELLIPSIS,.icon_only=true,.variant=CUI_BUTTON_GHOST){
                if(cui_menu_item(ui,"Install from VSIX\xe2\x80\xa6",.icon=CUI_ICON_DOWNLOAD))ext_picker=true;
                cui_menu_separator(ui);
                if(cui_menu_item(ui,"Show Installed Extensions",.icon=CUI_ICON_PACKAGE))ext_copy(ext_query,sizeof ext_query,"@installed");
                if(cui_menu_item(ui,"Show Popular Extensions",.icon=CUI_ICON_STAR))ext_copy(ext_query,sizeof ext_query,"@popular");
                if(cui_menu_item(ui,"Refresh",.icon=CUI_ICON_REFRESH_CW)){ext_request("ls",NULL);ext_popular_requested=false;}
                if(cui_menu_item(ui,"Clear Extensions Search Results",.icon=CUI_ICON_X,.disabled=!ext_query[0])){ext_query[0]=0;ext_result_n=0;ext_searched=false;}
            }
        }
        /* search as you type (debounced), Enter searches at once */
        int qr=cui_search(ui,"ext-query",ext_query,sizeof ext_query,.placeholder="Search Extensions in Open VSX",.size=CUI_SIZE_SM,.width=CUI_FILL);
        if(qr&CUI_CHANGED){ext_query_dirty=true;ext_query_edited=cui_time(ui);if(!ext_query[0]){ext_result_n=0;ext_searched=false;ext_query_dirty=false;}}
        if((qr&CUI_SUBMITTED)&&ext_query_market())ext_run_search();
        if(ext_query_dirty&&ext_query_market()){
            if(cui_time(ui)-ext_query_edited>=0.45&&!ext_busy_with("records-search",NULL))ext_run_search();
            else cui_request_wakeup(ui,0.1f);
        }
        if(ext_message[0]){
            cui_row(ui,.width=CUI_FILL,.pad_x=10,.pad_y=7,.gap=8,.align=CUI_ALIGN_START,.radius=FOLIO_UI_RADIUS_SMALL,.bg=CUI_COLOR_SURFACE_RAISED){
                cui_text(ui,ext_message_error?CUI_ICON_CIRCLE_ALERT:CUI_ICON_CHECK,.font=CUI_FONT_ICONS,.size=13,.color=ext_message_error?CUI_COLOR_DANGER:CUI_COLOR_SUCCESS);
                cui_text(ui,ext_message,.size=12,.width=CUI_FILL);
                if(cui_icon_button(ui,CUI_ICON_X,.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST,.tooltip="Dismiss"))ext_message[0]=0;
            }
        }
        bool only_installed=ext_query_is("@installed"),only_popular=ext_query_is("@popular"),market=ext_query_market();
        cui_scroll(ui,.id="ext-sidebar-list",.gap=1){
            /* INSTALLED */
            if(!only_popular){
                int shown=0;for(int i=0;i<ext_row_n;i++)if(ext_matches_query(&ext_rows[i]))shown++;
                bool hide_empty=market&&!shown;
                if(!hide_empty){
                    ext_section(ui,"sec-installed","INSTALLED",shown,&ext_section_installed,ext_busy_with("ls",NULL));
                    if(ext_section_installed){
                        if(!ext_row_n&&!ext_busy_with("ls",NULL)){
                            ext_list_message(ui,"No extensions installed. Search Open VSX above, or use \xe2\x80\xa6 > Install from VSIX.",false);
                        }
                        for(int i=0;i<ext_row_n;i++)if(ext_matches_query(&ext_rows[i]))ext_list_row(ui,&ext_rows[i],false);
                    }
                }
            }
            /* MARKETPLACE (search results) or POPULAR */
            if(!only_installed){
                if(market){
                    bool busy=ext_busy_with("records-search",NULL)||ext_query_dirty;
                    char title[64];snprintf(title,sizeof title,"%s",ext_query_is("@category:")?"MARKETPLACE \xc2\xb7 CATEGORY":"MARKETPLACE");
                    ext_section(ui,"sec-market",title,ext_result_n,&ext_section_market,busy);
                    if(ext_section_market){
                        if(!ext_result_n&&busy)ext_list_message(ui,"Searching Open VSX\xe2\x80\xa6",true);
                        else if(!ext_result_n&&ext_searched){char t[200];snprintf(t,sizeof t,"No extensions found for \"%s\".",ext_searched_for);ext_list_message(ui,t,false);}
                        for(int i=0;i<ext_result_n;i++)ext_list_row(ui,&ext_results[i],true);
                    }
                }else{
                    if(ext_section_market&&!ext_popular_requested){ext_popular_requested=true;ext_request("records-popular",NULL);}
                    bool busy=ext_busy_with("records-popular",NULL);
                    ext_section(ui,"sec-popular","POPULAR",ext_popular_n,&ext_section_market,busy);
                    if(ext_section_market){
                        if(!ext_popular_n&&busy)ext_list_message(ui,"Loading popular extensions from Open VSX\xe2\x80\xa6",true);
                        for(int i=0;i<ext_popular_n;i++)ext_list_row(ui,&ext_popular[i],true);
                    }
                }
            }
        }
    }
}

/* ---- extension editor tab ---------------------------------------------- */
static void ext_doc_release(void){free(ext_doc_text);ext_doc_text=NULL;ext_doc_path[0]=0;}
static const char *ext_doc(const char *path){
    if(!path||!path[0])return NULL;
    if(!strcmp(ext_doc_path,path))return ext_doc_text;
    ext_doc_release();ext_copy(ext_doc_path,sizeof ext_doc_path,path);
    FILE *f=fopen(path,"rb");if(!f)return NULL;
    size_t cap=512*1024;char *text=malloc(cap+1);
    if(text){size_t n=fread(text,1,cap,f);text[n]=0;ext_readme_clean(text);ext_doc_text=text;}
    fclose(f);return ext_doc_text;
}
static void ext_open_editor(const char *id,int tab){
    if(!id||!id[0])return;
    bool same=!strcasecmp(ext_selected,id)&&ext_editor_open;
    if(!same){ext_select(id);ext_doc_release();}
    ext_editor_open=ext_editor_active=ext_view_resident=true;ext_editor_tab_index=tab;
    if(strcasecmp(ext_market.id,id)){memset(&ext_market,0,sizeof ext_market);ext_copy(ext_market.id,sizeof ext_market.id,id);ext_request("market-details",id);}
}
static void ext_editor_close(void){ext_editor_open=ext_editor_active=false;ext_doc_release();}
/* Nothing in the Extensions view or editor tab is needed once both are
 * closed: the lists are re-read from folio-ext.py when the view opens
 * again (an open search query runs again). Settings such as the section
 * toggles and the selected extension stay. */
static void ext_release_view(void){
    ext_view_resident=false;
    ext_result_n=ext_row_n=ext_popular_n=0;ext_loaded=false;ext_popular_requested=false;ext_searched=false;
    if(ext_query[0]){ext_query_dirty=true;ext_query_edited=0;}
    ext_release_zero(ext_results,sizeof ext_results);ext_release_zero(ext_rows,sizeof ext_rows);ext_release_zero(ext_popular,sizeof ext_popular);
    ext_release_zero(&ext_detail,sizeof ext_detail);ext_release_zero(&ext_market,sizeof ext_market);
    ext_job.len=0;ext_release_zero(ext_job.output,sizeof ext_job.output);
    ext_doc_release();
}
static const char *ext_editor_title(void){
    if(ext_detail.loaded&&ext_detail.name[0])return ext_detail.name;
    if(ext_market.loaded&&ext_market.name[0])return ext_market.name;
    for(int i=0;i<ext_row_n;i++)if(!strcasecmp(ext_rows[i].id,ext_selected))return ext_rows[i].name;
    for(int i=0;i<ext_result_n;i++)if(!strcasecmp(ext_results[i].id,ext_selected))return ext_results[i].name;
    for(int i=0;i<ext_popular_n;i++)if(!strcasecmp(ext_popular[i].id,ext_selected))return ext_popular[i].name;
    return ext_selected;
}
static const ExtRow *ext_row_for(const char *id){
    for(int i=0;i<ext_row_n;i++)if(!strcasecmp(ext_rows[i].id,id))return &ext_rows[i];
    for(int i=0;i<ext_result_n;i++)if(!strcasecmp(ext_results[i].id,id))return &ext_results[i];
    for(int i=0;i<ext_popular_n;i++)if(!strcasecmp(ext_popular[i].id,id))return &ext_popular[i];
    return NULL;
}
static void ext_card_begin(cui_ctx *ui){cui_column_begin(ui,&(cui_box){.bg=CUI_COLOR_SURFACE,.border=1,.border_color=CUI_COLOR_BORDER_SUBTLE,.radius=10,.clip=true});}
static void ext_info_row(cui_ctx*ui,const char *label,const char *value){
    if(!value||!value[0])return;
    cui_column(ui,.width=CUI_FILL,.gap=1){
        cui_text(ui,label,.size=11.5f,.color=CUI_COLOR_TEXT_MUTED,.nowrap=true);
        cui_text(ui,value,.size=12.5f,.color=CUI_COLOR_FOREGROUND,.width=CUI_FILL);
    }
}
static void ext_open_link(const char *url){if(url&&(!strncmp(url,"https://",8)||!strncmp(url,"http://",7)))cui_app_open_url(url);}
static void ext_markdown(cui_ctx*ui,const char *id,const char *text){
    cui_markdown_result r=cui_markdown(ui,id,text,.size=13.5f);
    if(r.link)ext_open_link(r.link);
}
static void ext_features(cui_ctx*ui,bool installed,bool busy){
    bool tiny=responsive_tiny();
    if(!installed){
        cui_text(ui,"Install the extension to see the themes, languages and commands it contributes.",.color=CUI_COLOR_TEXT_SECONDARY);
        ext_card_begin(ui);
        set_section_header(ui,CUI_ICON_INFO,"What Folio uses from extensions","Folio reads extensions; it does not run the VS Code API.");
        set_row_begin(ui,"Color themes","Converted to a Folio theme, including editor and syntax colors.");cui_badge(ui,"Supported",.tone=CUI_TONE_SUCCESS,.size=CUI_SIZE_SM);set_row_end(ui);
        set_row_begin(ui,"Languages","File detection, comments, strings and keywords taken from the grammar.");cui_badge(ui,"Basic",.tone=CUI_TONE_INFO,.size=CUI_SIZE_SM);set_row_end(ui);
        set_row_begin(ui,"Commands","Node.js runs only for commands you trust, with your privileges.");cui_badge(ui,"Opt-in",.tone=CUI_TONE_WARNING,.size=CUI_SIZE_SM);set_row_end(ui);
        set_row_begin(ui,"Webviews, debuggers, language servers","Not available in Folio.");cui_badge(ui,"Not supported",.size=CUI_SIZE_SM);set_row_end(ui);
        cui_box_end(ui);
        return;
    }
    if(!ext_detail.loaded){cui_row(ui,.gap=8,.align=CUI_ALIGN_CENTER,.pad_y=10){cui_spinner(ui,16);cui_text(ui,"Reading the extension manifest",.color=CUI_COLOR_TEXT_SECONDARY);}return;}
    if(ext_detail.theme_n){
        ext_card_begin(ui);
        char d[96];snprintf(d,sizeof d,"%d color theme%s. Applying one replaces the current Folio theme.",ext_detail.theme_n,ext_detail.theme_n==1?"":"s");
        set_section_header(ui,CUI_ICON_PALETTE,"Color Themes",d);
        for(int i=0;i<ext_detail.theme_n;i++){
            ExtTheme *t=&ext_detail.themes[i];cui_push_id_int(ui,i);
            set_row_begin(ui,t->label,t->light?"Light":"Dark");
            if(!strcmp(theme.name,t->label))cui_badge(ui,"Active",.tone=CUI_TONE_ACCENT,.size=CUI_SIZE_SM);
            else if(cui_button(ui,"Apply",.size=CUI_SIZE_SM,.disabled=busy)){ext_theme_index=t->index;ext_extra(false);}
            set_row_end(ui);cui_pop_id(ui);
        }
        cui_box_end(ui);
    }
    if(ext_detail.lang_n){
        ext_card_begin(ui);
        set_section_header(ui,CUI_ICON_TYPE,"Languages and Grammars","File detection and basic highlighting from each grammar. Built-in languages keep Folio's own rules.");
        for(int i=0;i<ext_detail.lang_n;i++){
            ExtLang *l=&ext_detail.langs[i];cui_push_id_int(ui,i);
            char d[140];snprintf(d,sizeof d,"%s%s",l->exts[0]?"Files: ":"No file extensions",l->exts);
            set_row_begin(ui,l->name[0]?l->name:l->id,d);
            if(!strcmp(l->state,"enabled"))cui_badge(ui,"Highlighting on",.tone=CUI_TONE_SUCCESS,.dot=true,.size=CUI_SIZE_SM);
            else if(!strcmp(l->state,"built in"))cui_badge(ui,"Built in",.tone=CUI_TONE_INFO,.size=CUI_SIZE_SM);
            else if(l->exts[0]&&cui_button(ui,"Enable",.size=CUI_SIZE_SM,.disabled=busy))ext_request("languages",ext_selected);
            set_row_end(ui);cui_pop_id(ui);
        }
        cui_box_end(ui);
    }
    if(ext_detail.cmd_n){
        ext_card_begin(ui);
        set_section_header(ui,CUI_ICON_TERMINAL,"Commands","Runs in Node.js with your user privileges. It is not a sandbox.");
        set_row_begin(ui,"Trust this extension","Required before each run.");cui_switch(ui,"",&ext_trust);set_row_end(ui);
        int shown=tiny?6:ext_detail.cmd_n;
        for(int i=0;i<ext_detail.cmd_n&&i<shown;i++){
            ExtCmd *c=&ext_detail.cmds[i];cui_push_id_int(ui,i);
            set_row_begin(ui,c->title,c->id);
            if(cui_button(ui,"Run",.icon=CUI_ICON_PLAY,.size=CUI_SIZE_SM,.disabled=busy||!ext_trust,.tooltip=ext_trust?"Run in Node.js":"Turn on Trust first")){ext_copy(ext_command,sizeof ext_command,c->id);ext_extra(true);}
            set_row_end(ui);cui_pop_id(ui);
        }
        cui_box_end(ui);
    }
    if(!ext_detail.theme_n&&!ext_detail.lang_n&&!ext_detail.cmd_n)
        cui_text(ui,"This extension contributes nothing Folio can use yet (no themes, languages or commands).",.color=CUI_COLOR_TEXT_SECONDARY);
}
static void ext_info_column(cui_ctx*ui,bool installed,const ExtRow *row){
    const ExtMarket *m=ext_market.loaded&&!strcasecmp(ext_market.id,ext_selected)?&ext_market:NULL;
    cui_column(ui,.width=CUI_FILL,.gap=12){
        cui_text(ui,installed?"Installation":"Marketplace",.font=CUI_FONT_MEDIUM,.size=13);
        ext_info_row(ui,"Identifier",ext_selected);
        ext_info_row(ui,"Version",installed&&ext_detail.loaded?ext_detail.ver:m?m->ver:row?row->ver:"");
        if(installed&&m&&ext_detail.loaded&&strcmp(m->ver,ext_detail.ver)){char v[64];snprintf(v,sizeof v,"%s on Open VSX",m->ver);ext_info_row(ui,"Latest",v);}
        ext_info_row(ui,"Last Updated",m?m->date:row?row->date:"");
        ext_info_row(ui,"Publisher",m?m->publisher:installed?ext_detail.publisher:row?row->publisher:"");
        ext_info_row(ui,"License",installed&&ext_detail.license[0]?ext_detail.license:m?m->license:"");
        if(installed&&ext_detail.loaded)ext_info_row(ui,"Runtime",strstr(ext_detail.runtime,"Node")?"Has JavaScript. Folio never starts it on its own.":"Declarative: data only");
        const char *cats=installed&&ext_detail.categories[0]?ext_detail.categories:m?m->categories:"";
        if(cats[0]){
            cui_text(ui,"Categories",.size=11.5f,.color=CUI_COLOR_TEXT_MUTED);
            cui_row(ui,.gap=4,.wrap=true,.width=CUI_FILL){
                char buf[160];ext_copy(buf,sizeof buf,cats);
                for(char *t=strtok(buf,",");t;t=strtok(NULL,",")){while(*t==' ')t++;if(*t)cui_badge(ui,t,.size=CUI_SIZE_SM);}
            }
        }
        cui_separator(ui);
        cui_text(ui,"Resources",.font=CUI_FONT_MEDIUM,.size=13);
        char url[256];
        if(!ext_open_vsx_url(ext_selected,url,sizeof url)){if(cui_link(ui,"Open VSX"))ext_open_link(url);cui_tooltip(ui,url);}
        if(m&&m->repo[0]){char repo[200];ext_copy(repo,sizeof repo,m->repo);size_t n=strlen(repo);if(n>4&&!strcmp(repo+n-4,".git"))repo[n-4]=0;if(!strncmp(repo,"git+",4))memmove(repo,repo+4,strlen(repo+4)+1);if(cui_link(ui,"Repository"))ext_open_link(repo);cui_tooltip(ui,repo);}
    }
}
static void ext_editor(cui_ctx*ui){
    bool installed=ext_known_installed(ext_selected);
    const ExtRow *row=ext_row_for(ext_selected);
    const ExtMarket *m=ext_market.loaded&&!strcasecmp(ext_market.id,ext_selected)?&ext_market:NULL;
    bool busy=ext_job.pid>0;
    bool installing=ext_busy_with("download",ext_selected),removing=ext_busy_with("remove",ext_selected);
    const char *name=ext_editor_title();
    const char *ver=installed&&ext_detail.loaded?ext_detail.ver:m?m->ver:row?row->ver:"";
    const char *desc=installed&&ext_detail.loaded&&ext_detail.desc[0]?ext_detail.desc:m?m->desc:row?row->desc:"";
    const char *publisher=m&&m->publisher[0]?m->publisher:installed&&ext_detail.publisher[0]?ext_detail.publisher:row?row->publisher:"";
    const char *downloads=m?m->downloads:row&&!row->installed?row->extra:"";
    const char *rating=m?m->rating:row?row->rating:"";
    const char *icon=installed&&ext_detail.icon[0]?ext_detail.icon:m&&m->icon[0]?m->icon:row?row->icon:"";
    const char *readme=installed&&ext_detail.readme[0]?ext_detail.readme:m?m->readme:"";
    const char *changelog=installed&&ext_detail.changelog[0]?ext_detail.changelog:m?m->changelog:"";
    bool themes=installed&&ext_detail.loaded&&ext_detail.theme_n>0;
    cui_rect body=cui_get_rect(ui,cui_make_id(ui,"ext-editor-body"));
    bool stacked=body.w>0?body.w<760:responsive_compact();
    cui_scroll(ui,.id="ext-editor-scroll",.width=CUI_FILL,.height=CUI_FILL){
        cui_column(ui,.id="ext-editor-body",.width=CUI_FILL,.max_width=1180,.pad_x=stacked?18:32,.pad_y=stacked?16:26,.gap=18){
            /* header: icon, name + version, publisher | installs | rating, description, actions */
            cui_row(ui,.width=CUI_FILL,.gap=stacked?14:22,.align=CUI_ALIGN_START){
                ext_icon_tile(ui,icon,CUI_ICON_PACKAGE,stacked?72:104);
                cui_column(ui,.width=CUI_FILL,.gap=7){
                    cui_row(ui,.gap=10,.align=CUI_ALIGN_CENTER,.width=CUI_FILL){
                        cui_text(ui,name&&name[0]?name:ext_selected,.font=CUI_FONT_MEDIUM,.size=stacked?20:24,.nowrap=true);
                        if(ver&&ver[0]){char v[40];snprintf(v,sizeof v,"v%s",ver);cui_badge(ui,v,.size=CUI_SIZE_SM);}
                    }
                    cui_row(ui,.gap=12,.align=CUI_ALIGN_CENTER,.wrap=true){
                        if(publisher[0])cui_text(ui,publisher,.font=CUI_FONT_MEDIUM,.size=13,.color=CUI_COLOR_ACCENT,.nowrap=true);
                        if(downloads[0]){cui_box(ui,.width=CUI_PX(1),.height=CUI_PX(14),.bg=CUI_RGB(theme.c[TH_BORDER])){}cui_row(ui,.gap=4,.align=CUI_ALIGN_CENTER){cui_icon(ui,CUI_ICON_DOWNLOAD,13,CUI_COLOR_TEXT_SECONDARY);char d[64];snprintf(d,sizeof d,"%s installs",downloads);cui_text(ui,d,.size=13,.color=CUI_COLOR_TEXT_SECONDARY,.nowrap=true);}}
                        if(rating[0]){cui_box(ui,.width=CUI_PX(1),.height=CUI_PX(14),.bg=CUI_RGB(theme.c[TH_BORDER])){}
                            cui_row(ui,.gap=2,.align=CUI_ALIGN_CENTER){double v=atof(rating);for(int s=0;s<5;s++)cui_icon(ui,CUI_ICON_STAR,13,v>=s+0.5?CUI_RGB(0xE2B340):CUI_COLOR_TEXT_MUTED);
                                char rv[40];snprintf(rv,sizeof rv," %s%s%s%s",rating,m&&m->reviews[0]?" (":"",m&&m->reviews[0]?m->reviews:"",m&&m->reviews[0]?")":"");cui_text(ui,rv,.size=13,.color=CUI_COLOR_TEXT_SECONDARY,.nowrap=true);}}
                    }
                    if(desc&&desc[0])cui_text(ui,desc,.size=13.5f,.color=CUI_COLOR_TEXT_SECONDARY,.width=CUI_FILL);
                    cui_row(ui,.gap=8,.align=CUI_ALIGN_CENTER,.wrap=true,.pad_top=4){
                        if(!installed){
                            if(cui_button(ui,installing?"Installing":"Install",.icon=CUI_ICON_DOWNLOAD,.variant=CUI_BUTTON_PRIMARY,.size=CUI_SIZE_SM,.disabled=installing,.tooltip="Download from Open VSX, check its SHA-256 and unpack it. Nothing runs."))ext_install(ext_selected);
                            if(installing)cui_spinner(ui,16);
                        }else{
                            if(themes){
                                if(ext_detail.theme_n==1){if(cui_button(ui,"Set Color Theme",.icon=CUI_ICON_PALETTE,.variant=CUI_BUTTON_PRIMARY,.size=CUI_SIZE_SM,.disabled=busy)){ext_theme_index=ext_detail.themes[0].index;ext_extra(false);}}
                                else{
                                    /* several themes: a picker under the button (VS Code shows a quick pick) */
                                    if(cui_button(ui,"Set Color Theme",.icon=CUI_ICON_PALETTE,.icon_right=CUI_ICON_CHEVRON_DOWN,.variant=CUI_BUTTON_PRIMARY,.size=CUI_SIZE_SM,.disabled=busy))cui_popover_toggle(ui,"ext-theme-pick");
                                    cui_popover_opts po={.placement=CUI_PLACE_BOTTOM_START,.width=280,.pad=6,.gap=2};
                                    if(cui_popover_begin(ui,"ext-theme-pick",&po)){
                                        for(int i=0;i<ext_detail.theme_n;i++){cui_push_id_int(ui,i);
                                            if(cui_list_item(ui,ext_detail.themes[i].label,.icon=ext_detail.themes[i].light?CUI_ICON_SUN:CUI_ICON_MOON,.selected=!strcmp(theme.name,ext_detail.themes[i].label))&&!busy){ext_theme_index=ext_detail.themes[i].index;ext_extra(false);cui_popover_close(ui,"ext-theme-pick");}
                                            cui_pop_id(ui);}
                                        cui_popover_end(ui);
                                    }
                                }
                            }
                            int off=0;for(int i=0;i<ext_detail.lang_n;i++)if(!strcmp(ext_detail.langs[i].state,"off")&&ext_detail.langs[i].exts[0])off++;
                            if(off&&cui_button(ui,"Enable Languages",.icon=CUI_ICON_TYPE,.size=CUI_SIZE_SM,.disabled=busy,.tooltip="Turn on file detection and highlighting for the languages this extension adds"))ext_request("languages",ext_selected);
                            if(cui_button(ui,removing?"Uninstalling":"Uninstall",.icon=CUI_ICON_TRASH_2,.size=CUI_SIZE_SM,.disabled=busy,.tooltip="Delete the extension folder and anything Folio generated from it"))ext_request("remove",ext_selected);
                            if(removing)cui_spinner(ui,16);
                            cui_badge(ui,"Installed",.tone=CUI_TONE_SUCCESS,.dot=true,.size=CUI_SIZE_SM);
                        }
                    }
                }
            }
            /* tabs */
            static const char *const tab_full[]={"Details","Features","Changelog"};
            int tab_count=changelog[0]?3:2;
            if(ext_editor_tab_index>=tab_count)ext_editor_tab_index=0;
            cui_tabs(ui,"ext-editor-tabs",tab_full,tab_count,&ext_editor_tab_index);
            cui_box(ui,.dir=stacked?CUI_COLUMN:CUI_ROW,.width=CUI_FILL,.gap=stacked?18:36,.align=CUI_ALIGN_START){
                cui_column(ui,.width=CUI_FILL,.gap=14){
                    if(ext_editor_tab_index==0){
                        const char *text=ext_doc(readme);
                        if(text&&text[0])ext_markdown(ui,"ext-readme",text);
                        else if(!m&&!ext_market.failed&&ext_busy_with("market-details",ext_selected))cui_row(ui,.gap=8,.align=CUI_ALIGN_CENTER){cui_spinner(ui,16);cui_text(ui,"Loading details from Open VSX",.color=CUI_COLOR_TEXT_SECONDARY);}
                        else{cui_text(ui,desc&&desc[0]?desc:"This extension has no README.",.size=13.5f,.width=CUI_FILL);if(ext_market.failed&&!installed)cui_text(ui,"Open VSX could not be reached, so the README is not shown.",.size=12,.color=CUI_COLOR_TEXT_MUTED);}
                    }else if(ext_editor_tab_index==1)ext_features(ui,installed,busy);
                    else{const char *text=ext_doc(changelog);if(text&&text[0])ext_markdown(ui,"ext-changelog",text);else cui_text(ui,"No changelog.",.color=CUI_COLOR_TEXT_SECONDARY);}
                }
                if(!stacked){cui_column(ui,.width=CUI_PX(250)){ext_info_column(ui,installed,row);}}
                else{cui_separator(ui);ext_info_column(ui,installed,row);}
            }
        }
    }
}
/* The extension editor's tab in the editor tab strip (after the files). */
static void ext_editor_tab_strip(cui_ctx*ui){
    if(!ext_editor_open)return;
    bool on=ext_editor_active;
    char label[120];snprintf(label,sizeof label,"Extension: %.*s##ext-editor-tab",responsive_tiny()?20:40,ext_editor_title());
    if(a.n&&!on&&a.active!=a.n-1)cui_column(ui,.pad_y=12){cui_box(ui,.width=CUI_PX(1),.height=CUI_PX(16),.bg=CUI_RGB(theme.c[TH_BORDER])){}}
    cui_column(ui,.gap=0,.radius=FOLIO_UI_RADIUS_CONTROL,.bg=on?CUI_RGB(theme_tint(&theme,TH_BG,FOLIO_TINT_TAB_ACTIVE)):cui_alpha(CUI_RGB(0),0)){
        cui_row(ui,.gap=2,.pad_left=12,.pad_right=4,.pad_top=2,.align=CUI_ALIGN_CENTER){
            cui_text(ui,CUI_ICON_PACKAGE,.font=CUI_FONT_ICONS,.size=13,.color=CUI_COLOR_ACCENT);
            if(cui_button(ui,label,.variant=CUI_BUTTON_GHOST,.size=CUI_SIZE_SM,.color=on?CUI_COLOR_FOREGROUND:CUI_COLOR_TEXT_SECONDARY,.tooltip=ext_selected))ext_editor_active=true;
            cui_push_id(ui,"ext-editor-close");
            if(cui_icon_button(ui,CUI_ICON_X,.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST,.tooltip="Close tab"))ext_editor_close();
            cui_pop_id(ui);
        }
        cui_box(ui,.width=CUI_FILL,.height=CUI_PX(FOLIO_UI_TAB_UNDERLINE),.radius=1,.bg=on?CUI_RGB(theme.c[TH_ACCENT]):cui_alpha(CUI_RGB(0),0)){}
    }
}
static void git_detail(const char *hash){
 char context[PATH+80];
 snprintf(context,sizeof context,"%s\n%s",root,hash);
 if(git_info.pid&&folio_result_tag_matches(&git_info_tag,git_info_generation,context))return;
 if(git_info.pid)job_stop(&git_info);
 char *args[]={"git","--no-pager","show","--no-ext-diff","--no-color","--diff-merges=first-parent","--format=fuller","--patch",(char*)hash,NULL};
 folio_result_tag_begin(&git_info_tag,++git_info_generation,context);
 git_info.output[0]=0;git_info.len=0;
 git_info_busy=job_start(&git_info,root,args)==0;
}
static void team_git(int action){char *fetch[]={"git","fetch","--all",NULL};char *pull[]={"git","pull","--ff-only",NULL};char *push[]={"git","push",NULL};char *remote[]={"git","remote","-v",NULL};run_job(action==0?fetch:action==1?pull:action==2?push:remote,root);}
static Job git_status_job,git_branches_job;static bool git_panel_loaded;static char git_panel_root[PATH];
static unsigned long git_panel_generation;
static FolioResultTag git_status_tag,git_branches_tag;
static void git_panel_refresh(void){
 if(git_status_job.pid)job_stop(&git_status_job);
 if(git_branches_job.pid)job_stop(&git_branches_job);
 git_status_job.output[0]=0;git_status_job.len=0;git_status_job.exit_code=0;
 git_branches_job.output[0]=0;git_branches_job.len=0;git_branches_job.exit_code=0;
 ++git_panel_generation;
 folio_result_tag_begin(&git_status_tag,git_panel_generation,root);
 folio_result_tag_begin(&git_branches_tag,git_panel_generation,root);
 {char *args[]={"git","-c","color.status=false","status","--short","--branch",NULL};job_start(&git_status_job,root,args);}
 {char *args[]={"git","--no-pager","branch","--all","--no-color",NULL};job_start(&git_branches_job,root,args);}
 snprintf(git_panel_root,sizeof git_panel_root,"%s",root);git_panel_loaded=true;
}
static void git_panel_tick(void){
 job_poll(&git_status_job);
 job_poll(&git_branches_job);
 if(!folio_result_tag_matches(&git_status_tag,git_panel_generation,root)){
  git_status_job.output[0]=0;git_status_job.len=0;
 }
 if(!folio_result_tag_matches(&git_branches_tag,git_panel_generation,root)){
  git_branches_job.output[0]=0;git_branches_job.len=0;
 }
}
static const char *git_panel_branches_text(void){
 return folio_result_tag_matches(&git_branches_tag,git_panel_generation,root)
  ? git_branches_job.output : "Reading branches...";
}
static bool git_detail_current(void){
 char context[PATH+80];
 if(graph_selected<0||graph_selected>=git_graph.count)return false;
 snprintf(context,sizeof context,"%s\n%s",root,git_graph.nodes[graph_selected].hash);
 return folio_result_tag_matches(&git_info_tag,git_info_generation,context);
}
static const char *current_branch_name(void){
 static char branch[128];const char *t=git_panel_branches_text();if(!t)return NULL;
 for(const char *p=t;*p;){const char *end=strchr(p,'\n');size_t n=end?(size_t)(end-p):strlen(p);
  if(n>2&&p[0]=='*'&&p[1]==' '){size_t m=n-2;if(m>=sizeof branch)m=sizeof branch-1;memcpy(branch,p+2,m);branch[m]=0;return branch;}
  if(!end)break;p=end+1;}
 return NULL;}
static int git_changed_count(void){
 if(!folio_result_tag_matches(&git_status_tag,git_panel_generation,root))return 0;
 const char *t=git_status_job.output;int n=0;const char *p=t;
 if(!strncmp(p,"## ",3)){p=strchr(p,'\n');if(!p)return 0;p++;}
 for(;*p;){const char *end=strchr(p,'\n');size_t len=end?(size_t)(end-p):strlen(p);if(len>0)n++;if(!end)break;p=end+1;}
 return n;}
/* ---- Source Control workbench (Slate) ----
 * Left: commit box, branches, staged / changed files, repository actions.
 * Middle: commit graph (Graph or List) with ref pills and search.
 * Right: commit details, changed files with +/- counts and a coloured patch.
 * All data comes from real git output; nothing is mocked. */
static const char *folio_memmem(const char *h,size_t n,const char *needle,size_t k){if(!k||k>n)return NULL;for(size_t i=0;i+k<=n;i++)if(!memcmp(h+i,needle,k))return h+i;return NULL;}
static Job git_op;static bool git_op_busy;static int graph_view; /* 0 graph, 1 list */
typedef struct {char path[512];char x,y;} GitFile;
#define GIT_FILES_MAX 256
static GitFile git_files[GIT_FILES_MAX];static int git_file_count;static unsigned long git_files_gen;static size_t git_files_len;
typedef struct {char name[160];bool current,remote;} GitBranch;
#define GIT_BRANCH_MAX 64
static GitBranch git_branches[GIT_BRANCH_MAX];static int git_branch_count;static unsigned long git_branches_gen;static size_t git_branches_len;
typedef struct {char path[512];int added,removed;size_t start,end;} GitChange;
#define GIT_CHANGES_MAX 128
static GitChange git_changes[GIT_CHANGES_MAX];static int git_change_count,git_change_selected;static unsigned long git_detail_gen;static size_t git_detail_len;
static char git_detail_author[200],git_detail_date[96],git_detail_body[1024];
static void git_op_start(char *const args[]){if(git_op.pid){status("A git operation is running");return;}if(job_start(&git_op,root,args)){status("Could not start git");return;}git_op_busy=true;}
static void git_op_tick(void){if(!git_op.pid)return;job_poll(&git_op);if(git_op.pid)return;git_op_busy=false;status(git_op.exit_code?"Git command failed (see Terminal > Problems for details)":"Git command finished");if(git_op.exit_code&&git_op.len){char m[200];snprintf(m,sizeof m,"git: %.180s",git_op.output);for(char*p=m;*p;p++)if(*p=='\n')*p=' ';status(m);}git_panel_refresh();if(graph_open)graph_start();}
static void git_parse_files(void){
 const char *t=git_status_job.output;if(!folio_result_tag_matches(&git_status_tag,git_panel_generation,root)){git_file_count=0;return;}
 if(git_files_gen==git_panel_generation&&git_files_len==git_status_job.len)return;git_files_gen=git_panel_generation;git_files_len=git_status_job.len;git_file_count=0;
 for(const char*p=t;*p&&git_file_count<GIT_FILES_MAX;){const char*end=strchr(p,'\n');size_t n=end?(size_t)(end-p):strlen(p);
  if(n>3&&strncmp(p,"## ",3)){GitFile*f=&git_files[git_file_count++];f->x=p[0];f->y=p[1];size_t m=n-3;const char*arrow=folio_memmem(p+3,m," -> ",4);const char*s=p+3;if(arrow){m-=(size_t)(arrow+4-s);s=arrow+4;}if(m>=sizeof f->path)m=sizeof f->path-1;memcpy(f->path,s,m);f->path[m]=0;if(f->path[0]=='"'){size_t k=strlen(f->path);if(k>1&&f->path[k-1]=='"'){memmove(f->path,f->path+1,k-2);f->path[k-2]=0;}}}
  if(!end)break;p=end+1;}}
static void git_parse_branches(void){
 const char *t=git_branches_job.output;if(!folio_result_tag_matches(&git_branches_tag,git_panel_generation,root)){git_branch_count=0;return;}
 if(git_branches_gen==git_panel_generation&&git_branches_len==git_branches_job.len)return;git_branches_gen=git_panel_generation;git_branches_len=git_branches_job.len;git_branch_count=0;
 for(const char*p=t;*p&&git_branch_count<GIT_BRANCH_MAX;){const char*end=strchr(p,'\n');size_t n=end?(size_t)(end-p):strlen(p);
  if(n>2&&!folio_memmem(p,n," -> ",4)){GitBranch*b=&git_branches[git_branch_count];b->current=p[0]=='*';const char*s=p+2;size_t m=n-2;b->remote=!strncmp(s,"remotes/",8);if(b->remote){s+=8;m-=8;}if(m>=sizeof b->name)m=sizeof b->name-1;memcpy(b->name,s,m);b->name[m]=0;if(b->name[0]!='(')git_branch_count++;}
  if(!end)break;p=end+1;}}
static void git_parse_detail(void){
 if(!git_detail_current()){git_change_count=0;return;}
 if(git_detail_gen==git_info_generation&&git_detail_len==git_info.len)return;git_detail_gen=git_info_generation;git_detail_len=git_info.len;
 git_change_count=0;git_change_selected=0;git_detail_author[0]=git_detail_date[0]=git_detail_body[0]=0;
 const char*t=git_info.output;size_t bl=0;bool in_body=false;
 for(const char*p=t;*p;){const char*end=strchr(p,'\n');size_t n=end?(size_t)(end-p):strlen(p);
  if(!strncmp(p,"diff --git ",11))break;
  if(!strncmp(p,"Author: ",8)){size_t m=n-8;if(m>=sizeof git_detail_author)m=sizeof git_detail_author-1;memcpy(git_detail_author,p+8,m);git_detail_author[m]=0;}
  else if(!strncmp(p,"AuthorDate: ",12)){size_t m=n-12;if(m>=sizeof git_detail_date)m=sizeof git_detail_date-1;memcpy(git_detail_date,p+12,m);git_detail_date[m]=0;}
  else if(n>=4&&!strncmp(p,"    ",4)){in_body=true;size_t m=n-4;if(bl+m+2<sizeof git_detail_body){if(bl){git_detail_body[bl++]='\n';}memcpy(git_detail_body+bl,p+4,m);bl+=m;git_detail_body[bl]=0;}}
  else if(in_body&&n==0&&bl+1<sizeof git_detail_body){}
  if(!end)break;p=end+1;}
 for(const char*p=strstr(t,"diff --git ");p&&git_change_count<GIT_CHANGES_MAX;){GitChange*c=&git_changes[git_change_count++];memset(c,0,sizeof *c);c->start=(size_t)(p-t);const char*eol=strchr(p,'\n');const char*b=p+11;const char*sp=strstr(b," b/");if(sp&&(!eol||sp<eol)){const char*s=sp+3;size_t m=eol?(size_t)(eol-s):strlen(s);if(m>=sizeof c->path)m=sizeof c->path-1;memcpy(c->path,s,m);c->path[m]=0;}
  const char*next=strstr(p+11,"\ndiff --git ");const char*stop=next?next+1:t+strlen(t);c->end=(size_t)(stop-t);
  for(const char*q=eol?eol+1:stop;q<stop;){const char*e=memchr(q,'\n',(size_t)(stop-q));size_t n=e?(size_t)(e-q):(size_t)(stop-q);if(n&&q[0]=='+'&&strncmp(q,"+++ ",4))c->added++;else if(n&&q[0]=='-'&&strncmp(q,"--- ",4))c->removed++;if(!e)break;q=e+1;}
  p=next?next+1:NULL;}}
static unsigned lane_color(int lane){static const unsigned colors[]={0x2d8cff,0x98c379,0xe5c07b,0xc678dd,0x56b6c2,0xe06c75};return colors[lane%6];}
static void graph_paint(cui_ctx*ui,cui_rect r,void*u){int i=*(int*)u;GitNode*n=&git_graph.nodes[i];float base=r.x+16,step=14,y=r.y+r.h/2;bool list=graph_view==1;
 if(i==graph_selected){cui_draw_rect(ui,(cui_rect){r.x+2,r.y+2,r.w-4,r.h-4},CUI_CORNERS(8),CUI_RGB(theme.c[TH_ACTIVE]));cui_draw_rect(ui,(cui_rect){r.x+2,r.y+6,3,r.h-12},CUI_CORNERS(2),CUI_COLOR_ACCENT);}
 cui_push_clip(ui,r);float tx=r.x+16;
 if(!list){for(int j=0;j<=i;j++){GitNode*q=&git_graph.nodes[j];for(int k=0;k<q->parent_count;k++){int end=q->parent_row[k];if(end<0)end=git_graph.count;if(i<j||i>end)continue;int lane=q->parent_lane[k];float x=base+lane*step;cui_color c=CUI_RGB(lane_color(lane));if(i==j)cui_draw_line(ui,(cui_vec2){base+q->lane*step,y},(cui_vec2){x,r.y+r.h},1.6f,c);else if(i==end)cui_draw_line(ui,(cui_vec2){x,r.y},(cui_vec2){base+n->lane*step,y},1.6f,c);else cui_draw_line(ui,(cui_vec2){x,r.y},(cui_vec2){x,r.y+r.h},1.6f,c);}}
  cui_draw_circle(ui,(cui_vec2){base+n->lane*step,y},5.0f,CUI_RGB(lane_color(n->lane)));cui_draw_circle(ui,(cui_vec2){base+n->lane*step,y},2.4f,CUI_RGB(theme.c[TH_BG]));tx=base+git_graph.lanes*step+12;}
 float meta_w=r.w>620?250:120;float limit=r.x+r.w-meta_w;
 if(n->refs[0]){char ref[48];const char*s=n->refs;if(!strncmp(s,"HEAD -> ",8))s+=8;size_t m=strcspn(s,",");if(m>=sizeof ref)m=sizeof ref-1;memcpy(ref,s,m);ref[m]=0;cui_text_metrics tm=cui_measure_text(ui,CUI_FONT_MEDIUM,11,ref,-1);float w=tm.width+16;unsigned lc=lane_color(n->lane);cui_draw_rect(ui,(cui_rect){tx,y-11,w,22},CUI_CORNERS(6),cui_alpha(CUI_RGB(lc),0.22f));cui_draw_text(ui,CUI_FONT_MEDIUM,11,(cui_vec2){tx+8,y-7},CUI_RGB(lc),ref,-1);tx+=w+8;}
 cui_push_clip(ui,(cui_rect){tx,r.y,limit-tx-8>0?limit-tx-8:0,r.h});cui_draw_text(ui,CUI_FONT_BODY,13,(cui_vec2){tx,y-8},CUI_COLOR_FOREGROUND,n->subject,(int)strlen(n->subject));cui_pop_clip(ui);
 if(r.w>620)cui_draw_text(ui,CUI_FONT_BODY,12,(cui_vec2){limit,y-8},CUI_COLOR_TEXT_SECONDARY,n->author,(int)strlen(n->author));
 cui_text_metrics rm=cui_measure_text(ui,CUI_FONT_BODY,12,n->relative,-1);cui_draw_text(ui,CUI_FONT_BODY,12,(cui_vec2){r.x+r.w-rm.width-14,y-8},CUI_COLOR_TEXT_MUTED,n->relative,(int)strlen(n->relative));
 cui_pop_clip(ui);}
static bool git_section(cui_ctx*ui,const char*id,const char*title,int count,bool *open){bool clicked=false;cui_push_id(ui,id);cui_row(ui,.width=CUI_FILL,.gap=6,.pad_top=6){if(cui_icon_button(ui,*open?CUI_ICON_CHEVRON_DOWN:CUI_ICON_CHEVRON_RIGHT,.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST,.tooltip=*open?"Collapse":"Expand"))*open=!*open;cui_text(ui,title,.font=CUI_FONT_MEDIUM,.size=13,.nowrap=true);char c[16];snprintf(c,sizeof c,"%d",count);cui_badge(ui,c);cui_spacer(ui);clicked=true;}cui_pop_id(ui);return clicked;}
static void git_file_rows(cui_ctx*ui,bool staged){
 for(int i=0;i<git_file_count;i++){GitFile*f=&git_files[i];bool is_staged=f->x!=' '&&f->x!='?';bool is_changed=f->y!=' '||f->x=='?';if(staged?!is_staged:!is_changed)continue;
  char letter=staged?f->x:(f->x=='?'?'U':f->y);unsigned lc=letter=='M'?0xe5c07b:letter=='A'||letter=='U'?0x98c379:letter=='D'?0xe06c75:0x61afef;
  cui_push_id_int(ui,i*2+(staged?1:0));cui_row(ui,.width=CUI_FILL,.gap=6,.pad_x=4){bool on=staged;if(cui_checkbox(ui,"",&on)&&!git_op.pid){char *add[]={"git","add","--",f->path,NULL};char *unstage[]={"git","restore","--staged","--",f->path,NULL};git_op_start(staged?unstage:add);}
   if(cui_button(ui,f->path,.variant=CUI_BUTTON_GHOST,.size=CUI_SIZE_SM,.tooltip="Open file")){char p[PATH];int w=snprintf(p,sizeof p,"%s/%s",root,f->path);if(w>0&&w<(int)sizeof p&&letter!='D'){graph_open=false;load(p);}}
   char l[2]={letter,0};cui_spacer(ui);cui_text(ui,l,.font=CUI_FONT_MEDIUM,.size=12,.color=CUI_RGB(lc));}cui_pop_id(ui);}}
static void git_patch_view(cui_ctx*ui,const char*p,size_t len){
 int rows=0;const char*stop=p+len;while(p<stop&&rows<800){const char*e=memchr(p,'\n',(size_t)(stop-p));size_t n=e?(size_t)(e-p):(size_t)(stop-p);char line[600];size_t m=n<sizeof line-1?n:sizeof line-1;memcpy(line,p,m);line[m]=0;
  bool hdr=!strncmp(line,"diff --git",10)||!strncmp(line,"index ",6)||!strncmp(line,"+++ ",4)||!strncmp(line,"--- ",4)||!strncmp(line,"new file",8)||!strncmp(line,"deleted file",12);
  if(!hdr){bool add=line[0]=='+',del=line[0]=='-',hunk=line[0]=='@';cui_color bg=add?cui_alpha(CUI_RGB(0x98c379),0.14f):del?cui_alpha(CUI_RGB(0xe06c75),0.16f):CUI_TRANSPARENT;cui_color fg=hunk?CUI_COLOR_TEXT_MUTED:add?CUI_RGB(0xb5e0a0):del?CUI_RGB(0xf2a0a8):CUI_COLOR_FOREGROUND;
   cui_row(ui,.width=CUI_FILL,.bg=bg,.pad_x=8){cui_text(ui,line[0]?line:" ",.font=CUI_FONT_MONO,.size=12,.color=fg,.nowrap=true);}rows++;}
  if(!e)break;p=e+1;}
 if(rows>=800)cui_secondary(ui,"Patch display limited to 800 lines.");}
static void git_workspace(cui_ctx*ui){
 if(!git_panel_loaded||strcmp(git_panel_root,root))git_panel_refresh();
 git_parse_files();git_parse_branches();git_parse_detail();
 const char*branch=current_branch_name();int staged=0,changed=0,locals=0;
 for(int i=0;i<git_file_count;i++){if(git_files[i].x!=' '&&git_files[i].x!='?')staged++;if(git_files[i].y!=' '||git_files[i].x=='?')changed++;}
 for(int i=0;i<git_branch_count;i++)if(!git_branches[i].remote)locals++;
 static float left=.24f,left_stacked=.42f,ratio=.62f;static bool open_branches=true,open_staged=true,open_changed=true,open_repos=true;
 cui_split(ui,responsive_narrow()?"git-source-split-stacked":"git-source-split",responsive_narrow()?&left_stacked:&left,.vertical=responsive_narrow(),.min_first=responsive_narrow()?220:240,.min_second=responsive_narrow()?300:420){
  /* Source Control column */
  cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.bg=CUI_COLOR_SURFACE_MUTED,.pad=12,.gap=8){
   cui_row(ui,.width=CUI_FILL,.gap=4){cui_text(ui,"Source Control",.font=CUI_FONT_MEDIUM,.size=FOLIO_TYPE_TITLE,.nowrap=true,.width=CUI_FILL);
    if(cui_icon_button(ui,CUI_ICON_REFRESH_CW,.tooltip="Refresh",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST)){git_panel_refresh();graph_start();}
    cui_menu(ui,"...",.variant=CUI_BUTTON_GHOST,.icon=CUI_ICON_ELLIPSIS,.icon_only=true){if(cui_menu_item(ui,"Fetch all",.icon=CUI_ICON_DOWNLOAD)){char*args[]={"git","fetch","--all",NULL};git_op_start(args);}if(cui_menu_item(ui,"Pull (fast-forward only)",.icon=CUI_ICON_ARROW_DOWN)){char*args[]={"git","pull","--ff-only",NULL};git_op_start(args);}if(cui_menu_item(ui,"Push",.icon=CUI_ICON_UPLOAD)){char*args[]={"git","push",NULL};git_op_start(args);}if(cui_menu_item(ui,"Show remotes in terminal",.icon=CUI_ICON_TERMINAL))team_git(3);if(cui_menu_item(ui,"Back to editor",.icon=CUI_ICON_ARROW_LEFT))graph_open=false;}}
   cui_input(ui,"git-inline-message",git_message,sizeof git_message,.placeholder="Commit message");
   {char label[200];snprintf(label,sizeof label,"Commit to %.150s",branch?branch:"HEAD");if(cui_button(ui,label,.icon=CUI_ICON_CHECK,.variant=CUI_BUTTON_PRIMARY,.width=CUI_FILL,.disabled=!git_message[0]||!staged||git_op_busy,.loading=git_op_busy,.tooltip=staged?"Commit staged changes":"Stage files first")){char *args[]={"git","commit","-m",git_message,NULL};git_op_start(args);git_message[0]=0;}}
   cui_scroll(ui,.id="git-side",.height=CUI_FILL,.gap=2){
    git_section(ui,"branches","Branches",locals,&open_branches);
    if(open_branches){for(int i=0;i<git_branch_count;i++){GitBranch*b=&git_branches[i];if(b->remote)continue;cui_push_id_int(ui,i);cui_row(ui,.width=CUI_FILL,.gap=6,.pad_x=6,.bg=b->current?CUI_RGB(theme.c[TH_ACTIVE]):CUI_TRANSPARENT,.radius=6){cui_icon(ui,CUI_ICON_GIT_BRANCH,14,b->current?CUI_COLOR_ACCENT:CUI_COLOR_TEXT_SECONDARY);if(cui_button(ui,b->name,.variant=CUI_BUTTON_GHOST,.size=CUI_SIZE_SM,.color=b->current?CUI_COLOR_FOREGROUND:CUI_COLOR_TEXT_SECONDARY,.tooltip=b->current?"Current branch":"Switch to this branch")&&!b->current){char *args[]={"git","switch",b->name,NULL};git_op_start(args);}cui_spacer(ui);if(b->current)cui_badge(ui,"Current");}cui_pop_id(ui);}
     if(cui_button(ui,"New branch",.icon=CUI_ICON_PLUS,.variant=CUI_BUTTON_GHOST,.size=CUI_SIZE_SM))git_branch_open=true;}
    git_section(ui,"staged","Staged Files",staged,&open_staged);if(open_staged){if(!staged)cui_text(ui,"Nothing staged",.size=12,.color=CUI_COLOR_TEXT_MUTED);git_file_rows(ui,true);}
    git_section(ui,"changed","Changed Files",changed,&open_changed);if(open_changed){if(!changed)cui_text(ui,"Working tree clean",.size=12,.color=CUI_COLOR_TEXT_MUTED);git_file_rows(ui,false);}
    git_section(ui,"repos","Repositories",1,&open_repos);
    if(open_repos){cui_row(ui,.width=CUI_FILL,.gap=6,.pad_x=6){cui_icon(ui,CUI_ICON_FOLDER,14,CUI_COLOR_TEXT_SECONDARY);cui_text(ui,base(root),.size=13,.nowrap=true);cui_text(ui,"(this repo)",.size=12,.color=CUI_COLOR_TEXT_MUTED,.nowrap=true);}
     cui_row(ui,.gap=4,.pad_x=4){if(cui_button(ui,"Fetch",.icon=CUI_ICON_DOWNLOAD,.size=CUI_SIZE_SM,.variant=CUI_BUTTON_OUTLINE)){char*args[]={"git","fetch","--all",NULL};git_op_start(args);}if(cui_button(ui,"Pull",.icon=CUI_ICON_ARROW_DOWN,.size=CUI_SIZE_SM,.variant=CUI_BUTTON_OUTLINE)){char*args[]={"git","pull","--ff-only",NULL};git_op_start(args);}if(cui_button(ui,"Push",.icon=CUI_ICON_UPLOAD,.size=CUI_SIZE_SM,.variant=CUI_BUTTON_OUTLINE)){char*args[]={"git","push",NULL};git_op_start(args);}}}
   }
  }
  cui_split_next(ui);
  cui_split(ui,responsive_tiny()?"git-detail-split-stacked":"git-detail-split",&ratio,.vertical=responsive_tiny(),.min_first=responsive_tiny()?200:320,.min_second=responsive_tiny()?200:260){
   /* Commit graph */
   cui_column(ui,.height=CUI_FILL,.width=CUI_FILL,.pad=14,.gap=10,.bg=CUI_COLOR_SURFACE){
    cui_row(ui,.width=CUI_FILL,.gap=10){cui_icon(ui,CUI_ICON_GIT_BRANCH,20,CUI_COLOR_TEXT_SECONDARY);cui_column(ui,.gap=0,.width=CUI_FILL){cui_text(ui,"Commit Graph",.font=CUI_FONT_MEDIUM,.size=16,.nowrap=true);char sub[PATH+64];snprintf(sub,sizeof sub,"History, branches, and merges for %s",base(root));cui_text(ui,sub,.size=12,.color=CUI_COLOR_TEXT_MUTED,.nowrap=true);}
     static const char*views[]={"Graph","List"};static const char*view_icons[]={CUI_ICON_GIT_BRANCH,CUI_ICON_LIST};cui_segmented(ui,"graph-view",views,2,&graph_view,.size=CUI_SIZE_SM,.icons=view_icons);}
    static char graph_query[96];cui_row(ui,.width=CUI_FILL,.gap=8){cui_search(ui,"graph-query",graph_query,sizeof graph_query,.placeholder="Search commits...",.width=CUI_FILL);char cnt[32];snprintf(cnt,sizeof cnt,"%d commits",git_graph.count);cui_text(ui,cnt,.size=12,.color=CUI_COLOR_TEXT_MUTED,.nowrap=true);}
    if(graph_busy)cui_secondary(ui,"Reading commit history...");else if(graph_error[0])cui_secondary(ui,graph_error);
    else cui_scroll(ui,.id="graph-scroll",.gap=0,.height=CUI_FILL){for(int i=0;i<git_graph.count;i++){if(graph_query[0]&&!contains_ci(git_graph.nodes[i].subject,graph_query)&&!contains_ci(git_graph.nodes[i].author,graph_query)&&strncmp(git_graph.nodes[i].hash,graph_query,strlen(graph_query)))continue;cui_push_id_int(ui,i);cui_canvas_result rr=cui_canvas(ui,"graph-row",CUI_FILL,CUI_PX(graph_view?38:46),graph_paint,&i,sizeof i);if(rr.clicked){graph_selected=i;git_detail(git_graph.nodes[i].hash);}cui_pop_id(ui);}}
   }
   cui_split_next(ui);
   /* Commit details */
   cui_column(ui,.height=CUI_FILL,.width=CUI_FILL,.bg=CUI_COLOR_SURFACE_MUTED,.pad=14,.gap=8){
    cui_row(ui,.width=CUI_FILL){cui_text(ui,"Commit Details",.font=CUI_FONT_MEDIUM,.size=FOLIO_TYPE_TITLE,.width=CUI_FILL,.nowrap=true);if(cui_icon_button(ui,CUI_ICON_X,.tooltip="Back to editor",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST))graph_open=false;}
    if(graph_selected<0||graph_selected>=git_graph.count){cui_text(ui,"Select a commit to see its author, changed files and patch.",.size=13,.color=CUI_COLOR_TEXT_MUTED);}
    else{GitNode*n=&git_graph.nodes[graph_selected];
     cui_scroll(ui,.id="commit-details",.height=CUI_FILL,.gap=6){
      cui_text(ui,n->subject,.font=CUI_FONT_MEDIUM,.size=16);
      char h[16];snprintf(h,sizeof h,"%.8s",n->hash);cui_row(ui,.gap=6){cui_icon(ui,CUI_ICON_HASH,13,CUI_COLOR_TEXT_MUTED);cui_text(ui,h,.font=CUI_FONT_MONO,.size=12,.color=CUI_COLOR_TEXT_SECONDARY);}
      if(n->refs[0])cui_row(ui,.gap=6){cui_icon(ui,CUI_ICON_GIT_BRANCH,13,CUI_COLOR_TEXT_MUTED);cui_text(ui,n->refs,.size=12,.color=CUI_COLOR_TEXT_SECONDARY);}
      cui_row(ui,.gap=6){cui_icon(ui,CUI_ICON_USER,13,CUI_COLOR_TEXT_MUTED);cui_text(ui,git_detail_author[0]?git_detail_author:n->author,.size=12,.color=CUI_COLOR_TEXT_SECONDARY);}
      cui_row(ui,.gap=6){cui_icon(ui,CUI_ICON_CALENDAR,13,CUI_COLOR_TEXT_MUTED);char when[160];snprintf(when,sizeof when,"%s%s%s",n->relative,git_detail_date[0]?"  \u00b7  ":"",git_detail_date);cui_text(ui,when,.size=12,.color=CUI_COLOR_TEXT_SECONDARY);}
      if(git_info_busy&&!git_detail_current())cui_secondary(ui,"Reading commit...");
      else if(git_detail_current()){
       {const char*body=strchr(git_detail_body,'\n');if(body&&body[1])cui_text(ui,body+1,.size=13,.color=CUI_COLOR_TEXT_SECONDARY);}
       int add=0,del=0;for(int i=0;i<git_change_count;i++){add+=git_changes[i].added;del+=git_changes[i].removed;}
       cui_row(ui,.width=CUI_FILL,.gap=6,.pad_top=6){cui_text(ui,"Changes",.font=CUI_FONT_MEDIUM,.size=13);char c[16];snprintf(c,sizeof c,"%d",git_change_count);cui_badge(ui,c);cui_spacer(ui);char s1[24],s2[24];snprintf(s1,sizeof s1,"+%d",add);snprintf(s2,sizeof s2,"-%d",del);cui_text(ui,s1,.size=12,.color=CUI_RGB(0x98c379));cui_text(ui,s2,.size=12,.color=CUI_RGB(0xe06c75));}
       for(int i=0;i<git_change_count;i++){GitChange*c=&git_changes[i];cui_push_id_int(ui,i);cui_row(ui,.width=CUI_FILL,.gap=6,.pad_x=6,.radius=6,.bg=i==git_change_selected?CUI_RGB(theme.c[TH_ACTIVE]):CUI_TRANSPARENT){cui_icon(ui,CUI_ICON_FILE_TEXT,13,CUI_COLOR_TEXT_SECONDARY);if(cui_button(ui,c->path,.variant=CUI_BUTTON_GHOST,.size=CUI_SIZE_SM))git_change_selected=i;cui_spacer(ui);char s1[24],s2[24];snprintf(s1,sizeof s1,"+%d",c->added);snprintf(s2,sizeof s2,"-%d",c->removed);cui_text(ui,s1,.size=12,.color=CUI_RGB(0x98c379));cui_text(ui,s2,.size=12,.color=CUI_RGB(0xe06c75));}cui_pop_id(ui);}
       if(git_change_count&&git_change_selected<git_change_count){GitChange*c=&git_changes[git_change_selected];
        cui_column(ui,.width=CUI_FILL,.gap=0,.radius=8,.border=1,.clip=true,.bg=CUI_RGB(theme.c[TH_BG])){cui_row(ui,.width=CUI_FILL,.pad=8,.gap=6){cui_icon(ui,CUI_ICON_CODE,13,CUI_COLOR_TEXT_SECONDARY);cui_text(ui,c->path,.size=12,.font=CUI_FONT_MEDIUM,.nowrap=true,.width=CUI_FILL);}
         git_patch_view(ui,git_info.output+c->start,c->end-c->start);}}
      }
     }
    }
   }
  }
 }
}
static void extra_dialogs(cui_ctx*ui){


 if(cui_file_picker(ui,"image-picker",&image_picker,image_path,sizeof image_path,.filter="*.png;*.jpg;*.jpeg")){struct stat st;if(!stat(image_path,&st)&&S_ISREG(st.st_mode)&&st.st_size<=16*1024*1024){if(image_texture)cui_image_destroy(ui,image_texture);image_texture=cui_image_load(ui,image_path,&image_w,&image_h);memset(&image_view,0,sizeof image_view);image_open=image_texture!=0;if(!image_open)status("Image load failed");}else status("Image missing or exceeds 16 MiB file limit");}
 cui_dialog(ui,"Image preview",&image_open,.width=840)FOLIO_DIALOG_BODY(ui,"image-preview-body"){if(image_texture)cui_image_viewer(ui,"image-view",image_texture,image_w,image_h,&image_view,.height=CUI_PX(420),.checkerboard=true);}
 if(!image_open&&image_texture){cui_image_destroy(ui,image_texture);image_texture=0;}
 if(cui_file_picker(ui,"icon-theme-picker",&icons_picker,icons_path,sizeof icons_path,.filter="*.json")){status(icon_theme_load(&file_icons,icons_path)?"Invalid icon theme":"Icon theme loaded");}

 if(cui_file_picker(ui,"preview-file",&preview_picker,preview_path,sizeof preview_path)){if(pv_start(&preview_worker,preview_kind,preview_path))status("Cannot start preview");else {preview_busy=true;preview_dialog=true;preview_text[0]=0;}}
 if(preview_busy&&pv_result(&preview_worker,preview_text,sizeof preview_text))preview_busy=false;
 if(preview_busy&&!preview_dialog)pv_cancel(&preview_worker);
 cui_dialog(ui,"Read-only file preview",&preview_dialog,.width=840)FOLIO_DIALOG_BODY(ui,"file-preview-body"){cui_text(ui,preview_path,.nowrap=true);if(preview_busy){cui_secondary(ui,"Loading in background...");if(cui_button(ui,"Cancel preview",.icon=CUI_ICON_X))pv_cancel(&preview_worker);}else cui_code_editor(ui,"file-preview",preview_text,sizeof preview_text,.read_only=true,.height=420,.lang="text",.size=12,.no_line_numbers=true);}
 Doc*m=doc_by_id(markdown_id);if(!m)markdown_open=false;
 cui_dialog(ui,"Markdown preview",&markdown_open,.width=780){if(m){cui_scroll(ui,.id="markdown-view",.gap=8){cui_markdown(ui,"markdown",m->code,.size=font_size);}}}
 Doc*d=doc_by_id(diff_id);if(!d)diff_open=false;
 cui_dialog(ui,"Saved file vs current buffer",&diff_open,.width=900)FOLIO_DIALOG_BODY(ui,"saved-diff-body"){if(d){if(cui_button(ui,diff_split?"Show inline":"Show side by side"))diff_split=!diff_split;cui_diff_view(ui,"saved-diff",diff_before,d->code,.mode=diff_split?CUI_DIFF_SPLIT:CUI_DIFF_INLINE,.language=lang(d),.old_title="Saved on disk",.new_title="Current buffer",.current=&diff_current,.height=420);}}
 cui_dialog(ui,"Git commit staged changes",&git_commit_open,.width=520){cui_input(ui,"commit-message",git_message,sizeof git_message,.placeholder="Commit message");cui_dialog_footer(ui){if(cui_button(ui,"Commit",.icon=CUI_ICON_CHECK)&&git_message[0]){char *args[]={"git","commit","-m",git_message,NULL};run_job(args,root);git_commit_open=false;}}}
 cui_dialog(ui,"Create Git branch",&git_branch_open,.width=520){cui_input(ui,"branch-name",git_branch,sizeof git_branch,.placeholder="feature/name");cui_dialog_footer(ui){if(cui_button(ui,"Create",.icon=CUI_ICON_PLUS)&&git_branch[0]&&git_branch[0]!='-'){char *args[]={"git","branch","--",git_branch,NULL};run_job(args,root);git_branch_open=false;}}}
}
/* Folio F-06 logo (packaging/folio.svg), flattened cubic paths in a 512 box. */
static const float folio_logo_paths[][2]={
 {73,280},{82,160},{142,91},{244,91},{359,91},{396,91},{424,79},{446,60},{451,56},{450,63},{441,141},{400,191},{333,191},{228,191},{162,191},{111,218},{76,281},{73,286},{73,280},
 {61,448},{61,394},{61,307},{117,241},{210,241},{322,241},{349,241},{372,230},{387,216},{391,212},{390,219},{382,282},{343,328},{296,328},{208,328},{66,450},{61,454},{61,448},{61,448}};
static void paint_brand(cui_ctx*ui,cui_rect r,void*u){(void)u;
 /* White F-06 logo only: no background tile. SVG paths, cached coverage. */
 enum{GRID=136,SEG=16,MAXP=512};
 static unsigned char cover[GRID*GRID];static bool ready;
 if(!ready){ready=true;
  static float pts[MAXP][2];int starts[2]={0,0},counts[2]={0,0};
  const int seg_start[2]={0,19};
  for(int path=0;path<2;path++){starts[path]=path?counts[0]:0;int n=0;
   for(int seg=0;seg<6;seg++){const float (*c)[2]=folio_logo_paths+seg_start[path]+seg*3;
    for(int i=(seg?1:0);i<=SEG;i++){float t=(float)i/SEG,m=1-t;
     pts[starts[path]+n][0]=m*m*m*c[0][0]+3*m*m*t*c[1][0]+3*m*t*t*c[2][0]+t*t*t*c[3][0];
     pts[starts[path]+n][1]=m*m*m*c[0][1]+3*m*m*t*c[1][1]+3*m*t*t*c[2][1]+t*t*t*c[3][1];n++;}}
   counts[path]=n;}
  for(int gy=0;gy<GRID;gy++){float ly=(gy+0.5f)*512.0f/GRID;
   for(int path=0;path<2;path++){float xs[16];int nx=0;
    for(int i=0;i<counts[path];i++){float x1=pts[starts[path]+i][0],y1=pts[starts[path]+i][1];
     float x2=pts[starts[path]+(i+1)%counts[path]][0],y2=pts[starts[path]+(i+1)%counts[path]][1];
     if((y1<=ly&&y2>ly)||(y2<=ly&&y1>ly)){if(nx<16)xs[nx++]=x1+(ly-y1)/(y2-y1)*(x2-x1);}}
    for(int i=0;i<nx;i++)for(int j=i+1;j<nx;j++)if(xs[j]<xs[i]){float t=xs[i];xs[i]=xs[j];xs[j]=t;}
    for(int i=0;i+1<nx;i+=2){int gx0=(int)(xs[i]*GRID/512.0f),gx1=(int)(xs[i+1]*GRID/512.0f);
     if(gx0<0)gx0=0;if(gx1>=GRID)gx1=GRID-1;
     for(int gx=gx0;gx<=gx1;gx++)cover[gy*GRID+gx]=255;}}}}
 /* Fit the glyph bounding box (x 61-451, y 56-454 in viewBox units) to the
 * canvas, so the logo reads as only the white F: no dark margin around it.
 * The canvas was already transparent; the dark surround was the header
 * showing through the glyph's margins. */
 /* Violet header: the white F-06 mark on an accent tile, lit from the top
  * (mix towards white) and deepened at the bottom; Slate gets a blue tile. */
 {uint32_t acc=theme.c[TH_ACCENT];cui_draw_rect_gradient(ui,r,CUI_CORNERS(r.w*0.26f),CUI_RGB(theme_mix(acc,0xffffff,0.18f)),CUI_RGB(theme_mix(acc,0x000000,0.18f)));}
 r=(cui_rect){r.x+r.w*0.22f,r.y+r.h*0.21f,r.w*0.56f,r.h*0.58f};
 /* Fit the glyph bounding box (x 61-451, y 56-454 in viewBox units). Each
  * row of coverage is drawn as horizontal runs, not one rect per cell:
  * ~300 rects instead of ~10,000 keeps the draw list (and RAM) small. */
 const float bx0=61,by0=56,bx1=451,by1=454;
 float sx=r.w/(bx1-bx0),sy=r.h/(by1-by0);
 float cell=512.0f/GRID;
 for(int gy=0;gy<GRID;gy++){float vy=(gy+0.5f)*cell;float y=r.y+(vy-by0)*sy-cell*sy/2;
  for(int gx=0;gx<GRID;){if(!cover[gy*GRID+gx]){gx++;continue;}int start=gx;while(gx<GRID&&cover[gy*GRID+gx])gx++;
   float x0=r.x+(start*cell-bx0)*sx,x1=r.x+(gx*cell-bx0)*sx;
   cui_draw_rect(ui,(cui_rect){x0,y,x1-x0,cell*sy+0.5f},CUI_CORNERS(0),CUI_RGB(0xffffff));}}}
static bool agent_path_dirty(const char *path,void *user){(void)user;for(int i=0;i<a.n;i++){Doc*d=&a.d[i];if(!d->path[0]||!d->dirty)continue;char *r=realpath(d->path,NULL);bool same=r&&!strcmp(r,path);free(r);if(same)return true;}return false;}
static void agent_file_written(const char *path,void *user){(void)user;cached_root[0]=0;for(int i=0;i<a.n;i++){Doc*d=&a.d[i];if(!d->path[0]||d->dirty)continue;char *r=realpath(d->path,NULL);bool same=r&&!strcmp(r,path);free(r);if(!same)continue;struct stat stamp;if(!read_text_stamp(d->path,d->code,CAP,&stamp)){d->stamp=stamp;d->external=false;d->generation++;d->revision++;last_edit_ms=monotonic_ms();}}status("Agent updated a file");}
static void go_home(void){settings_open=false;ext_panel=false;graph_open=false;collab_open=false;search_panel=false;a.sidebar=true;}
static void agent_toggle(void){agent_open=!agent_open;ask_hidden=false;if(agent_open){settings_open=false;graph_open=false;collab_open=false;}}
static void workbench_agent(cui_ctx*ui,int*line,int*col){if(agent_open&&!perf_focus){cui_split(ui,responsive_narrow()?"agent-split-stacked":"agent-split",&agent_ratio,.vertical=responsive_narrow(),.min_first=responsive_narrow()?160:320,.min_second=responsive_narrow()?220:340){workbench(ui,line,col);cui_split_next(ui);agent_ui_panel(ui,&agent,&agent_open,&agent_settings_open);}}else workbench(ui,line,col);}
static void frame(cui_ctx*ui,void*user){(void)user;double started=perf_profile?perf_now():0;perf_editor_ms=0;advanced_sync();advanced_ui_begin();graph_tick();ext_tick(ui);git_panel_tick();git_op_tick();if(!git_panel_loaded||strcmp(git_panel_root,root))git_panel_refresh();language_tick(false);collab_tick();{static char agent_root_seen[PATH];if(strcmp(agent_root_seen,root)){snprintf(agent_root_seen,sizeof agent_root_seen,"%s",root);agent_set_root(&agent,root);}Doc*ad=current();snprintf(agent.active_file,sizeof agent.active_file,"%s",ad&&ad->path[0]?ad->path:"");agent_tick(&agent);}watch_files();session_autosave_tick();int line=1,col=1;bool was_running=job.pid>0;job_poll(&job);console_sync();if(was_running&&!job.pid){if(graph_open){git_panel_refresh();graph_start();}if(run_after_build&&job.exit_code==0){run_after_build=0;char *args[]={build_path,NULL};run_job(args,root);}else {run_after_build=0;status(job.exit_code==0?"Command finished":"Command failed");}}terminal_ui_end_frame();terminal_ui_tick();if(!initialized){cui_set_input_hook(ui,capture_input,NULL);cui_set_theme(ui,a.dark?CUI_THEME_DARK:CUI_THEME_LIGHT);cui_terminal_init(&console,console_text,sizeof console_text,console_lines,4096);console_ready=true;cui_font_set_role(ui,CUI_FONT_BODY,CUI_FONT_DISPLAY);initialized=true;}apply_theme(ui);{cui_vec2 viewport=cui_viewport_size(ui);if(viewport.x>0)responsive_width=viewport.x;if(viewport.y>0)responsive_height=viewport.y;}
 if(!icons_picker&&!image_picker&&!image_open&&!rename_open&&!rename_review&&!preview_picker&&!preview_dialog&&!markdown_open&&!diff_open&&!git_commit_open&&!git_branch_open&&!theme_open&&!theme_import&&!theme_export&&!intelligence_open&&!problems_open&&!lsp_result_open&&!a.opening&&!a.saving&&!a.closing&&!folder_picker&&!language_picker&&!palette&&!quick_open&&!command_panel&&!settings_open&&!agent_settings_open&&!fs_dialog_open&&!replace_open&&!commands_open&&!complete_open){if(key_action(ui,0))newdoc();if(key_action(ui,1))a.opening=true;if(key_action(ui,2))save_current();if(key_action(ui,3))request_close();if(key_action(ui,4))quick_open=true;if(key_action(ui,5))a.sidebar=!a.sidebar;if(key_action(ui,6))replace_open=true;if(key_action(ui,7)){if(lsp_enabled&&server.ready)language_request(1);else complete_prepare();}if(key_action(ui,8))language_request(3);if(key_action(ui,9))language_request(2);if(key_action(ui,10))commands_open=true;if(key_action(ui,11)&&a.n>1)a.active=(a.active+1)%a.n;if(key_action(ui,12)&&a.n>1)a.active=(a.active+a.n-1)%a.n;}
 cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.bg=CUI_COLOR_BACKGROUND,.gap=0){
 /* Violet header (docs/UI-VIOLET-2.7.md): F tile + wordmark, six menus with
  * icons (Preview and Language live inside View and Edit), the command pill,
  * then notifications, account and the agent panel toggle. */
 cui_row(ui,.pad_x=responsive_tiny()?8:FOLIO_UI_TITLE_BAR_PAD+4,.pad_y=responsive_tiny()?7:(responsive_compact()?9:11),.gap=4,.align=CUI_ALIGN_CENTER,.bg=CUI_RGB(theme.c[TH_HEADER]),){cui_canvas(ui,"brand",CUI_PX(responsive_tiny()?28:FOLIO_UI_BRAND_TILE),CUI_PX(responsive_tiny()?28:FOLIO_UI_BRAND_TILE),paint_brand,NULL,0);if(!responsive_narrow()){cui_text(ui,"Folio",.font=CUI_FONT_MEDIUM,.size=FOLIO_TYPE_TITLE+2,.color=CUI_COLOR_FOREGROUND,.nowrap=true);cui_box(ui,.width=CUI_PX(responsive_compact()?8:22)){}}cui_accent prev_accent=cui_get_accent(ui);cui_set_accent(ui,CUI_ACCENT_NEUTRAL);cui_menu(ui,"File",.icon=CUI_ICON_FILE,.variant=CUI_BUTTON_LINK,.icon_only=responsive_header_narrow()){if(cui_menu_item(ui,"New file",.icon=CUI_ICON_PLUS))newdoc();if(cui_menu_item(ui,"Open file",.icon=CUI_ICON_FILE_TEXT))a.opening=true;if(cui_menu_item(ui,"Open folder",.icon=CUI_ICON_FOLDER_OPEN))folder_picker=true;if(cui_menu_item(ui,"Save",.icon=CUI_ICON_SAVE))save_current();if(cui_menu_item(ui,"Save all",.icon=CUI_ICON_SAVE))save_all();if(cui_menu_item(ui,"Save as",.icon=CUI_ICON_SAVE))a.saving=current()!=NULL;if(cui_menu_item(ui,"Close tab",.icon=CUI_ICON_X))request_close();}cui_menu(ui,"Edit",.icon=CUI_ICON_PENCIL,.variant=CUI_BUTTON_LINK,.icon_only=responsive_header_narrow()){if(cui_menu_item(ui,"Find in file",.icon=CUI_ICON_SEARCH,.shortcut="Ctrl F")){search_panel=true;a.sidebar=true;}if(cui_menu_item(ui,"Language mode",.icon=CUI_ICON_CODE))palette=true;if(cui_menu_item(ui,"Find and replace",.icon=CUI_ICON_SEARCH))replace_open=true;if(cui_menu_item(ui,"Trim trailing whitespace",.icon=CUI_ICON_PENCIL))trim_text();if(cui_menu_item(ui,"Undo bulk edit",.icon=CUI_ICON_UNDO_2))undo_external();if(cui_menu_item(ui,"Select word",.icon=CUI_ICON_TYPE))select_pending=true;if(cui_menu_item(ui,"Word completion",.icon=CUI_ICON_CODE,.shortcut=cui_shortcut_label(ui,bindings[7].combo)))complete_prepare();if(cui_menu_item(ui,"Reload from disk",.icon=CUI_ICON_REFRESH_CW))reload_current();cui_menu_separator(ui);cui_menu_label(ui,"Language");if(cui_menu_item(ui,"Syntax language",.icon=CUI_ICON_CODE))palette=true;if(cui_menu_item(ui,"Import custom language",.icon=CUI_ICON_DOWNLOAD))language_picker=true;if(cui_menu_item(ui,"Create custom language",.icon=CUI_ICON_PLUS))create_custom_language();if(cui_menu_item(ui,"Reload custom languages",.icon=CUI_ICON_REFRESH_CW))reload_custom_languages(true);if(cui_menu_item(ui,"Start / configure server",.icon=CUI_ICON_SETTINGS))intelligence_open=true;if(cui_menu_item(ui,"Completion",.icon=CUI_ICON_CODE))language_request(1);if(cui_menu_item(ui,"Hover",.icon=CUI_ICON_SEARCH))language_request(2);if(cui_menu_item(ui,"Go to definition",.icon=CUI_ICON_ARROW_RIGHT))language_request(3);if(cui_menu_item(ui,"Find references",.icon=CUI_ICON_SEARCH))language_request(4);if(cui_menu_item(ui,"Rename symbol",.icon=CUI_ICON_PENCIL))rename_open=true;if(cui_menu_item(ui,"Problems",.icon=CUI_ICON_LIST))problems_open=true;}cui_menu(ui,"View",.icon=CUI_ICON_LAYERS,.variant=CUI_BUTTON_LINK,.icon_only=responsive_header_narrow()){if(cui_menu_item(ui,"Settings",.icon=CUI_ICON_SETTINGS))settings_open=true;if(cui_menu_item(ui,"Color themes",.icon=CUI_ICON_PALETTE))theme_open=true;if(cui_menu_item(ui,"Import file icon theme",.icon=CUI_ICON_FOLDER))icons_picker=true;if(cui_menu_item(ui,"Split editor",.icon=CUI_ICON_LIST))split_toggle();if(cui_menu_item(ui,"Advanced editor",.icon=CUI_ICON_CODE,.checked=advanced_mode)){advanced_mode=!advanced_mode;settings_save();}if(cui_menu_item(ui,"Command palette",.icon=CUI_ICON_KEYBOARD))commands_open=true;if(cui_menu_item(ui,"Workspace home",.icon=CUI_ICON_HOUSE))go_home();if(cui_menu_item(ui,"Explorer",.icon=CUI_ICON_FOLDER))a.sidebar=!a.sidebar;if(cui_menu_item(ui,"Language mode",.icon=CUI_ICON_CODE))palette=true;if(cui_menu_item(ui,"Overview",.icon=CUI_ICON_LIST,.checked=minimap))minimap=!minimap;if(cui_menu_item(ui,"Terminal / Output",.icon=CUI_ICON_TERMINAL,.checked=output_panel))output_panel=!output_panel;if(cui_menu_item(ui,"AI Agent",.icon=CUI_ICON_SPARKLES,.checked=agent_open))agent_toggle();if(cui_menu_item(ui,"Agent settings",.icon=CUI_ICON_SLIDERS_HORIZONTAL))agent_settings_open=true;cui_menu_separator(ui);cui_menu_label(ui,"Preview");if(cui_menu_item(ui,"Markdown (active file)",.icon=CUI_ICON_FILE_TEXT))open_markdown();if(cui_menu_item(ui,"Compare with saved file",.icon=CUI_ICON_CODE))open_saved_diff();if(cui_menu_item(ui,"Hex viewer",.icon=CUI_ICON_CODE))preview_select(0);if(cui_menu_item(ui,"SQLite viewer",.icon=CUI_ICON_DATABASE))preview_select(1);if(cui_menu_item(ui,"ZIP / tar explorer",.icon=CUI_ICON_PACKAGE))preview_select(2);if(cui_menu_item(ui,"JSON tree",.icon=CUI_ICON_LIST))preview_select(3);if(cui_menu_item(ui,"Image viewer",.icon=CUI_ICON_IMAGE))image_picker=true;if(cui_menu_item(ui,"Workspace disk usage",.icon=CUI_ICON_DATABASE)&&!preview_busy){snprintf(preview_path,sizeof preview_path,"%s",root);if(!pv_start(&preview_worker,4,root)){preview_busy=true;preview_dialog=true;preview_text[0]=0;}}}cui_menu(ui,"Run",.icon=CUI_ICON_PLAY,.variant=CUI_BUTTON_LINK,.icon_only=responsive_header_narrow()){if(cui_menu_item(ui,"Build C/C++",.icon=CUI_ICON_CODE))build_run(false);if(cui_menu_item(ui,"Run current file",.icon=CUI_ICON_PLAY))build_run(true);if(cui_menu_item(ui,"Custom task",.icon=CUI_ICON_TERMINAL))command_panel=true;if(cui_menu_item(ui,"Show terminal",.icon=CUI_ICON_TERMINAL))output_panel=true;if(cui_menu_item(ui,"Stop",.icon=CUI_ICON_SQUARE))job_stop(&job);}cui_menu(ui,"Git",.icon=CUI_ICON_GIT_BRANCH,.variant=CUI_BUTTON_LINK,.icon_only=responsive_header_narrow()){if(cui_menu_item(ui,"Status",.icon=CUI_ICON_LIST))git_action(0);if(cui_menu_item(ui,"Diff",.icon=CUI_ICON_CODE))git_action(1);if(cui_menu_item(ui,"Log",.icon=CUI_ICON_LIST))git_action(2);if(cui_menu_item(ui,"Stage current file",.icon=CUI_ICON_PLUS))git_file(true);if(cui_menu_item(ui,"Unstage current file",.icon=CUI_ICON_UNDO_2))git_file(false);if(cui_menu_item(ui,"Commit staged changes",.icon=CUI_ICON_CHECK))git_commit_open=true;if(cui_menu_item(ui,"Create branch",.icon=CUI_ICON_GIT_BRANCH))git_branch_open=true;if(cui_menu_item(ui,"Branch list",.icon=CUI_ICON_GIT_BRANCH)){char *args[]={"git","branch","--list",NULL};run_job(args,root);}if(cui_menu_item(ui,"Graphical commit history",.icon=CUI_ICON_GIT_BRANCH)){graph_start();}if(cui_menu_item(ui,"Fetch team changes",.icon=CUI_ICON_DOWNLOAD))team_git(0);if(cui_menu_item(ui,"Pull team changes (ff-only)",.icon=CUI_ICON_ARROW_DOWN))team_git(1);if(cui_menu_item(ui,"Push commits",.icon=CUI_ICON_UPLOAD))team_git(2);if(cui_menu_item(ui,"Commit graph (text)",.icon=CUI_ICON_GIT_BRANCH)){char *args[]={"git","--no-pager","log","--graph","--oneline","--decorate","--all","-n","100",NULL};run_job(args,root);}}cui_menu(ui,"Terminal",.icon=CUI_ICON_SQUARE_TERMINAL,.variant=CUI_BUTTON_LINK,.icon_only=responsive_header_narrow()){if(cui_menu_item(ui,"Toggle console",.icon=CUI_ICON_TERMINAL))output_panel=!output_panel;if(cui_menu_item(ui,"New interactive shell",.icon=CUI_ICON_TERMINAL)){if(terminal_ui_available()){terminal_ui_open(root);interactive_terminal=true;output_panel=true;}else status("Install libvterm-dev and rebuild");}if(cui_menu_item(ui,"Run task",.icon=CUI_ICON_PLAY))command_panel=true;if(cui_menu_item(ui,"Stop",.icon=CUI_ICON_SQUARE))job_stop(&job);}cui_set_accent(ui,prev_accent);cui_spacer(ui);if(responsive_header_narrow()){if(header_icon(ui,"cmd-icon",CUI_ICON_SEARCH,"Search or run command",false))quick_open=true;}else if(command_pill(ui,responsive_compact()?260:FOLIO_UI_COMMAND_WIDTH))quick_open=true;cui_box(ui,.width=CUI_PX(responsive_compact()?4:14)){}{char bell_tip[200];snprintf(bell_tip,sizeof bell_tip,"Problems and notifications%s%s",a.msg[0]?": ":"",a.msg);if(header_icon(ui,"bell",CUI_ICON_BELL,bell_tip,problems_open))problems_open=true;}if(!responsive_tiny()&&header_icon(ui,"account",CUI_ICON_CIRCLE_USER,"Account and settings",settings_open)){if(settings_open)settings_save();settings_open=!settings_open;}if(header_icon(ui,"agent-panel",NULL,"Toggle the AI agent panel",agent_open))agent_toggle();}
 cui_row(ui,.width=CUI_FILL,.height=CUI_FILL,.gap=0){cui_column(ui,.width=CUI_PX(responsive_tiny()?44:(rail_labels()?FOLIO_UI_RAIL_WIDTH_EXPANDED:FOLIO_UI_RAIL_WIDTH)),.height=CUI_FILL,.bg=CUI_RGB(theme.c[TH_RAIL]),.pad_x=0,.pad_y=responsive_tiny()?5:10,.gap=responsive_short()?2:(rail_labels()?8:6),){
 if(rail_icon(ui,"explorer",CUI_ICON_FOLDER,"Explorer",!settings_open&&a.sidebar&&!search_panel&&!graph_open&&!ext_panel)){settings_open=false;a.sidebar=ext_panel||graph_open||search_panel||!a.sidebar;ext_panel=false;graph_open=false;search_panel=false;collab_open=false;}
 if(rail_icon(ui,"search",CUI_ICON_SEARCH,"Search",!settings_open&&a.sidebar&&search_panel&&!graph_open&&!ext_panel)){settings_open=false;a.sidebar=ext_panel||graph_open||!search_panel||!a.sidebar;ext_panel=false;graph_open=false;search_panel=true;collab_open=false;}
 if(rail_icon(ui,"git",CUI_ICON_GIT_BRANCH,"Source Control",graph_open&&!settings_open)){settings_open=false;if(graph_open)graph_open=false;else {git_panel_loaded=false;graph_start();}}
 /* Extensions is a side bar view, like Explorer and Search (VS Code):
  * a second click on the active item hides the side bar. */
 if(rail_icon(ui,"extensions",CUI_ICON_PACKAGE,"Extensions",!settings_open&&a.sidebar&&ext_panel&&!graph_open)){settings_open=false;a.sidebar=graph_open||!ext_panel||!a.sidebar;ext_panel=true;search_panel=false;graph_open=false;collab_open=false;}
 if(rail_icon(ui,"run",CUI_ICON_PLAY,"Run",output_panel)){output_panel=true;build_run(true);}
 /* The AI agent toggle moved to the header's panel button (Violet). */

 if(collab_available()&&rail_icon(ui,"collaboration",CUI_ICON_USERS,"Collaboration",collab_open)){settings_open=false;graph_open=false;collab_open=!collab_open;if(collab_open){search_panel=false;a.sidebar=false;}}
 cui_spacer(ui);
 cui_row(ui,.width=CUI_FILL,.pad_x=rail_labels()?18:10,.pad_y=2){cui_box(ui,.width=CUI_FILL,.height=CUI_PX(1),.bg=CUI_RGB(theme.c[TH_BORDER])){}}
 if(rail_icon(ui,"settings",CUI_ICON_SETTINGS,"Settings",settings_open)){if(settings_open)settings_save();settings_open=!settings_open;}
 }
 if(settings_open)settings_workspace(ui);else if(graph_open)git_workspace(ui);else if(collab_open&&collab_available()){static float collab_ratio=.68f,collab_stacked_ratio=.45f;cui_split(ui,responsive_narrow()?"collab-workbench-stacked":"collab-workbench",responsive_narrow()?&collab_stacked_ratio:&collab_ratio,.vertical=responsive_narrow(),.min_first=responsive_narrow()?220:520,.min_second=responsive_narrow()?220:340){workbench_agent(ui,&line,&col);cui_split_next(ui);collab_panel(ui);}}else if(a.sidebar&&!perf_focus){if(sidebar_right){static float right_ratio=.82f;cui_split(ui,"workbench-right",&right_ratio,.min_first=responsive_editor_min(),.min_second=responsive_sidebar_min()){workbench_agent(ui,&line,&col);cui_split_next(ui);explorer(ui);}}else{cui_split(ui,"workbench",&a.split,.min_first=responsive_sidebar_min(),.min_second=responsive_editor_min()){explorer(ui);cui_split_next(ui);workbench_agent(ui,&line,&col);}}}else workbench_agent(ui,&line,&col);}
 /* Violet status bar: branch, sync, problems | encoding, EOL, language,
  * cursor, indentation, notifications; thin dividers between groups. The
  * workspace name moved out (it heads the Explorer); messages still show. */
 cui_row(ui,.bg=CUI_RGB(theme.c[TH_STATUS]),.pad_x=responsive_tiny()?8:16,.pad_y=FOLIO_UI_STATUS_PAD,.gap=responsive_tiny()?6:10,.align=CUI_ALIGN_CENTER){
  #define STATUS_DIVIDER() cui_box(ui,.width=CUI_PX(1),.height=CUI_PX(16),.bg=CUI_RGB(theme.c[TH_BORDER])){}
  if(!responsive_tiny()){const char *branch=current_branch_name();if(branch){char blabel[160];int changed=git_changed_count();if(changed)snprintf(blabel,sizeof blabel,"%s +%d",branch,changed);else snprintf(blabel,sizeof blabel,"%s",branch);if(cui_button(ui,blabel,.icon=CUI_ICON_GIT_BRANCH,.icon_right=CUI_ICON_CHEVRON_DOWN,.variant=CUI_BUTTON_GHOST,.size=CUI_SIZE_SM,.tooltip="Open Source Control")){graph_start();}if(cui_icon_button(ui,CUI_ICON_REFRESH_CW,.tooltip="Fetch from remotes",.variant=CUI_BUTTON_GHOST,.size=CUI_SIZE_SM,.disabled=git_op.pid>0)){char*args[]={"git","fetch","--all",NULL};git_op_start(args);}STATUS_DIVIDER();}
   int errs=0,warns=0,infos=0;for(int di=0;di<server.count;di++){if(server.diag[di].severity==1)errs++;else if(server.diag[di].severity==2)warns++;else infos++;}char dl[3][16];snprintf(dl[0],16,"%d",errs);snprintf(dl[1],16,"%d",warns);snprintf(dl[2],16,"%d",infos);
   cui_row(ui,.gap=0){if(cui_button(ui,dl[0],.icon=CUI_ICON_CIRCLE_X,.variant=CUI_BUTTON_GHOST,.size=CUI_SIZE_SM,.tooltip="Errors - open Problems",.color=errs?CUI_TOKEN_COLOR(CUI_TOKEN_DANGER):CUI_COLOR_TEXT_SECONDARY))problems_open=true;if(cui_button(ui,dl[1],.icon=CUI_ICON_TRIANGLE_ALERT,.variant=CUI_BUTTON_GHOST,.size=CUI_SIZE_SM,.tooltip="Warnings - open Problems",.color=warns?CUI_TOKEN_COLOR(CUI_TOKEN_WARNING):CUI_COLOR_TEXT_SECONDARY))problems_open=true;if(cui_button(ui,dl[2],.icon=CUI_ICON_INFO,.variant=CUI_BUTTON_GHOST,.size=CUI_SIZE_SM,.tooltip="Info - open Problems",.color=CUI_COLOR_TEXT_SECONDARY))problems_open=true;}}
  if(!responsive_narrow()&&a.msg[0])cui_text(ui,a.msg,.color=CUI_COLOR_TEXT_MUTED,.size=FOLIO_TYPE_CAPTION+1,.nowrap=true);
  cui_spacer(ui);
  const char *langname=current()?syntax_language_name(mode(current())):"Plain text";
  if(!responsive_tiny()){cui_text(ui,"UTF-8",.color=CUI_COLOR_TEXT_SECONDARY,.size=FOLIO_TYPE_CAPTION+1,.nowrap=true);cui_box(ui,.width=CUI_PX(6)){}cui_text(ui,"LF",.color=CUI_COLOR_TEXT_SECONDARY,.size=FOLIO_TYPE_CAPTION+1,.nowrap=true);
   if(cui_button(ui,langname,.icon=CUI_ICON_CODE,.variant=CUI_BUTTON_GHOST,.size=CUI_SIZE_SM,.tooltip="Change language mode"))palette=true;STATUS_DIVIDER();}
  char pos[64];snprintf(pos,sizeof pos,"Ln %d, Col %d",line,col);
  if(responsive_tiny()){char bar[192];snprintf(bar,sizeof bar,"%s  %s",langname,pos);cui_text(ui,bar,.color=CUI_COLOR_TEXT_SECONDARY,.size=FOLIO_TYPE_CAPTION+1,.nowrap=true);}
  else{char sp[32];snprintf(sp,sizeof sp,"Spaces: %d",indent);cui_text(ui,pos,.color=CUI_COLOR_TEXT_SECONDARY,.size=FOLIO_TYPE_CAPTION+1,.nowrap=true);cui_box(ui,.width=CUI_PX(8)){}cui_text(ui,sp,.color=CUI_COLOR_TEXT_SECONDARY,.size=FOLIO_TYPE_CAPTION+1,.nowrap=true);STATUS_DIVIDER();
   if(cui_icon_button(ui,CUI_ICON_BELL,.tooltip=a.msg[0]?a.msg:"Notifications: task output",.variant=CUI_BUTTON_GHOST,.size=CUI_SIZE_SM,.selected=output_panel))output_panel=!output_panel;}
  #undef STATUS_DIVIDER
 }}
 extensions_ui(ui);agent_ui_settings(ui,&agent,&agent_settings_open);fs_dialog(ui);theme_dialog(ui);language_dialogs(ui);extra_dialogs(ui);
 static bool was_quick; if(quick_open&&!was_quick)index_refresh();if(!quick_open&&was_quick)index_clear();was_quick=quick_open;
 cui_dialog(ui,"Find and replace",&replace_open,.width=460){cui_input(ui,"needle",search,sizeof search,.placeholder="Find (case sensitive)");cui_input(ui,"replacement",replacement,sizeof replacement,.placeholder="Replace with");cui_dialog_footer(ui){if(cui_button(ui,"Replace next"))replace_text(false);if(cui_button(ui,"Replace all",.variant=CUI_BUTTON_PRIMARY))replace_text(true);}}
 cui_dialog(ui,"Word completion",&complete_open,.width=400){if(!completion_count)cui_secondary(ui,"No matching words");cui_scroll(ui,.id="completion-list",.gap=1){for(int i=0;i<completion_count;i++){if(cui_list_item(ui,completions[i])){complete_apply(completions[i]);complete_open=false;}}}}
 static const cui_command cmds[]={ {"New file",CUI_ICON_PLUS,"File","Ctrl N"},{"Open file",CUI_ICON_FOLDER_OPEN,"File","Ctrl O"},{"Save all",CUI_ICON_SAVE,"File",NULL},{"Find and replace",CUI_ICON_SEARCH,"Edit","Ctrl H"},{"Trim trailing whitespace",NULL,"Edit",NULL},{"Reload from disk",NULL,"File",NULL},{"Split editor",NULL,"View",NULL},{"Toggle theme",CUI_ICON_MOON,"View",NULL},{"Settings",CUI_ICON_SETTINGS,"View",NULL},{"Quick Open",CUI_ICON_SEARCH,"File","Ctrl P"},{"Run current file",CUI_ICON_PLAY,"Run",NULL}};
 switch(cui_command_palette(ui,&commands_open,cmds,11)){case 0:newdoc();break;case 1:a.opening=true;break;case 2:save_all();break;case 3:replace_open=true;break;case 4:trim_text();break;case 5:reload_current();break;case 6:split_toggle();break;case 7:toggle_theme(ui);break;case 8:settings_open=true;break;case 9:quick_open=true;break;case 10:build_run(true);break;default:break;}

 cui_dialog(ui,"Quick Open",&quick_open,.width=560){cui_search(ui,"quick-query",quick_query,sizeof quick_query,.placeholder="Filter workspace paths");if(index_limited)cui_secondary(ui,"Index limit reached (5000 files or depth 12)");cui_scroll(ui,.id="quick-results",.gap=1){int shown=0;for(int i=0;i<index_count&&shown<200;i++){const char*p=index_paths[i];if(quick_query[0]&&!strstr(p,quick_query))continue;shown++;cui_push_id(ui,p);if(file_row(ui,p,0,false,false,false,false)){load(p);quick_open=false;}cui_pop_id(ui);}}}
 cui_dialog(ui,"Run custom task",&command_panel,.description="Runs a shell command in the current folder. Only run commands you trust.",.width=520){cui_input(ui,"command",command,sizeof command,.placeholder="make test");cui_dialog_footer(ui){if(cui_button(ui,"Cancel",.icon=CUI_ICON_X))command_panel=false;if(cui_button(ui,"Run",.variant=CUI_BUTTON_PRIMARY)){custom_task();command_panel=false;}}}
 if(cui_file_picker(ui,"custom-language",&language_picker,language_path,sizeof language_path,.filter="*.json"))import_custom_language(language_path);
  if(cui_file_picker(ui,"open",&a.opening,a.path,sizeof a.path))load(a.path);
 if(cui_file_picker(ui,"folder",&folder_picker,a.path,sizeof a.path,.folders=true))snprintf(root,sizeof root,"%s",a.path);
 if(cui_file_picker(ui,"save",&a.saving,a.path,sizeof a.path,.save=true,.name=current()?current()->name:"untitled.c"))save(current(),a.path);
 cui_dialog(ui,"Select language",&palette,.width=460){static char language_query[64];cui_search(ui,"language-query",language_query,sizeof language_query,.placeholder="Search languages");cui_secondary(ui,"Custom languages can be added from Language > Import custom language.");cui_scroll(ui,.id="languages",.gap=2){for(int i=0;i<syntax_language_count();i++){int m=syntax_language_mode_at(i);const char*name=syntax_language_name(m);const char*id=syntax_language_id(m);if(language_query[0]&&!contains_ci(name,language_query)&&!contains_ci(id,language_query))continue;char label[160];snprintf(label,sizeof label,"%s%s##language-%d",name,syntax_language_is_custom(m)?"  (custom)":"",m);cui_push_id_int(ui,m);if(cui_list_item(ui,label,.selected=current()&&current()->mode==m)){if(current()){current()->mode=m;current()->lsp_epoch=0;}palette=false;}cui_pop_id(ui);}}}
 cui_dialog(ui,"Discard changes?",&a.closing,.description="This document has unsaved changes.",.width=360){cui_dialog_footer(ui){if(cui_button(ui,"Cancel",.icon=CUI_ICON_X))a.closing=false;if(cui_button(ui,"Discard",.variant=CUI_BUTTON_DANGER)){close_doc();a.closing=false;}}}
 ext_icons_end_frame(ui); /* icons nothing drew this frame are freed now */
 if(agent.http.pid||agent.command.pid||git_op.pid||job.pid||ext_job.pid||git_status_job.pid||git_branches_job.pid||graph_busy||git_info_busy||lsp_enabled||preview_busy||terminal_ui_alive()||collab_client.active)cui_request_wakeup(ui,.025f);else if(a.n)cui_request_wakeup(ui,1.0f);
 if(search_panel){int running=0,truncated=0;ws_snapshot(&workspace_search,NULL,0,&running,&truncated);if(running)cui_request_wakeup(ui,.05f);}
 if(perf_profile){static unsigned frames;static double sum,peak,ed,begin;double now=perf_now(),elapsed=now-started;if(!begin)begin=now;frames++;sum+=elapsed;ed+=perf_editor_ms;if(elapsed>peak)peak=elapsed;if(now-begin>=2000){fprintf(stderr,"Folio profile: frames=%u body_avg=%.2fms body_max=%.2fms editor_avg=%.2fms\n",frames,sum/frames,peak,ed/frames);frames=0;sum=peak=ed=0;begin=now;}}
}
static void configure_render_profile(void){
#ifdef __GLIBC__
    /* One malloc arena: Folio's worker threads allocate little, and extra
     * arenas only keep freed memory resident. */
    mallopt(M_ARENA_MAX,1);
#endif
#ifndef FOLIO_ULTRALITE
    /* Low-memory default: CPU rendering unless GPU rendering is enabled in
     * Settings or FOLIO_GPU=1. Explicit SDL/CUI environment always wins. */
    if(!gpu_render&&!getenv("FOLIO_GPU")){
        setenv("CUI_RENDERER","software",0);
        setenv("SDL_RENDER_DRIVER","software",0);
        setenv("SDL_FRAMEBUFFER_ACCELERATION","0",0);
    }
#endif
#ifdef FOLIO_ULTRALITE
    setenv("SDL_VIDEODRIVER","x11",0);
    setenv("SDL_FRAMEBUFFER_ACCELERATION","0",1);
    setenv("SDL_RENDER_DRIVER","software",1);
    setenv("CUI_RENDERER","software",1);
#endif
}
int main(int argc,char**argv){{char exe[PATH];
#if defined(__APPLE__)
 uint32_t exe_cap=sizeof exe;ssize_t n=_NSGetExecutablePath(exe,&exe_cap)==0?(ssize_t)strlen(exe):-1;
#elif defined(_WIN32)
 ssize_t n=(ssize_t)folio_exe_path(exe,sizeof exe);
 if(!getenv("HOME")&&getenv("USERPROFILE")){char home[PATH];snprintf(home,sizeof home,"%s",getenv("USERPROFILE"));for(char*c=home;*c;c++)if(*c=='\\')*c='/';setenv("HOME",home,1);}
#else
 ssize_t n=readlink("/proc/self/exe",exe,sizeof exe-1);
#endif
if(n>0){exe[n]=0;char *q=strrchr(exe,'/');if(q){*q=0;q=strrchr(exe,'/');if(q){*q=0;size_t k=strlen(exe);const char suffix[]="/extensions/folio-ext.py";if(k+sizeof suffix<=sizeof ext_tool){memcpy(ext_tool,exe,k);memcpy(ext_tool+k,suffix,sizeof suffix);if(access(ext_tool,R_OK))ext_tool[0]=0;}}}}if(!ext_tool[0]&&access("/usr/share/folio/extensions/folio-ext.py",R_OK)==0)strcpy(ext_tool,"/usr/share/folio/extensions/folio-ext.py");}if(ws_init(&workspace_search))return 1;if(pv_init(&preview_worker)){ws_destroy(&workspace_search);return 1;}perf_profile=getenv("FOLIO_PROFILE")!=NULL;perf_focus=getenv("FOLIO_FOCUS_TEST")!=NULL;a.sidebar=true;a.dark=true;a.split=.21f;settings_load();configure_render_profile();collab_init();keys_load();theme_builtin(&theme,a.dark?FOLIO_THEME_DEFAULT_DARK:1);const char*home=getenv("HOME");if(home){int n=snprintf(theme_path,sizeof theme_path,"%s/.folio-theme.json",home);if(n<0||n>=PATH)theme_path[0]=0;else if(theme_load(&theme,theme_path)==0)a.dark=theme.dark;}session_init();{char ap[PATH]="";const char*xdg=getenv("XDG_CONFIG_HOME");if(xdg&&xdg[0])snprintf(ap,sizeof ap,"%s/folio/agent.json",xdg);else if(home)snprintf(ap,sizeof ap,"%s/.config/folio/agent.json",home);agent_init(&agent,ap[0]?ap:NULL);agent.host=(AgentHost){agent_path_dirty,agent_file_written,NULL};}status("Ready");if(!getcwd(root,sizeof root))strcpy(root,".");if(argc==1&&!strcmp(base(root),"build")){char *slash=strrchr(root,'/');if(slash&&slash!=root)*slash=0;}reload_custom_languages(false);session_prepare(argc==1);for(int i=1;i<argc;i++){struct stat st;if(!stat(argv[i],&st)&&S_ISDIR(st.st_mode)){if(argv[i][0]=='/')snprintf(root,sizeof root,"%s",argv[i]);else {char cwd[PATH];if(getcwd(cwd,sizeof cwd)){int n=snprintf(root,sizeof root,"%s/%s",cwd,argv[i]);if(n<0||n>=PATH)strcpy(root,cwd);}}}else load(argv[i]);}int window_width=1440,window_height=900;{const char*w=getenv("FOLIO_WINDOW_WIDTH"),*h=getenv("FOLIO_WINDOW_HEIGHT");if(w)window_width=clamp(atoi(w),360,7680);if(h)window_height=clamp(atoi(h),320,4320);}int rc=cui_app_run(&(cui_app_desc){.title="Folio 2.7.0",.app_id="folio",.theme=a.dark?CUI_THEME_DARK:CUI_THEME_LIGHT,.continuous=getenv("FOLIO_CONTINUOUS")!=NULL,.no_vsync=getenv("FOLIO_NO_VSYNC")!=NULL,.width=window_width,.height=window_height,.min_width=360,.min_height=320,.accent=CUI_ACCENT_BLUE},frame,&a);advanced_sync();folio_collab_client_close(&collab_client);job_stop(&ext_job);if(ext_theme_file[0])unlink(ext_theme_file);job_stop(&graph_job);job_stop(&git_info);job_stop(&ext_job);job_stop(&git_status_job);job_stop(&git_branches_job);agent_free(&agent);advanced_cleanup();terminal_ui_close_all();rename_clear();pv_destroy(&preview_worker);ws_destroy(&workspace_search);language_reset();persist_theme();settings_save();if(!session_save()&&!session_save_disabled)fprintf(stderr,"Could not save Folio session recovery data\n");job_stop(&job);for(int i=0;i<a.n;i++)free(a.d[i].code);index_clear();if(build_path[0])unlink(build_path);return rc;}
