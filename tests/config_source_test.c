#include <cleartty/config_source.h>
#include <cleartty/terminal.h>
#include <tinytest.h>
#include <file/fs.h>
#include <core/fmt.h>
#include <string.h>

typedef struct source_entry { const char *name, *path, *text; uint64_t object, object_high; } source_entry;
#define HINT_FILES \
    "[hint.Files]\nsource=regex\npattern=\"([^:]+):([0-9]+)\"\naction=copy\ntarget=1\n" \
    "alphabet=asdf\nmatches=64\nwork=65536\ntext_bytes=65536\nstorage_bytes=1048576\n"
typedef struct source_fixture {
    source_entry entries[CLEARTTY_CONFIG_MAX_FILES + 1u];
    size_t count, reads;
    bool bounds_correct, parent_matched;
    const char *parent_check_name, *parent_expected;
} source_fixture;

static cleartty_status source_read(void *context, vstr parent, vstr name, size_t max_bytes, cleartty_config_file *out) {
    source_fixture *f = context;
    ++f->reads;
    if (f->parent_check_name != NULL && vstr_eq(name, vstr_from_cstr(f->parent_check_name)))
        f->parent_matched = vstr_eq(parent, vstr_from_cstr(f->parent_expected)) != 0;
    if (max_bytes != CLEARTTY_CONFIG_MAX_SOURCE_BYTES) f->bounds_correct = false;
    for (size_t i = 0u; i < f->count; ++i) {
        const source_entry *entry = &f->entries[i];
        if (!vstr_eq(name, vstr_from_cstr(entry->name))) continue;
        if (i != 0u && parent.len == 0u) f->bounds_correct = false;
        size_t length = strlen(entry->text);
        if (length > max_bytes) return CLEARTTY_CAPACITY_EXCEEDED;
        const cleartty_config_file file = {.path=vstr_from_cstr(entry->path),.text=vstr_from_buf(entry->text,length),
            .device=1u,.object=entry->object,.object_high=entry->object_high};
        return cleartty_config_file_copy(cleartty_heap_allocator(),&file,out);
    }
    return CLEARTTY_IO_ERROR;
}

suite("owning configuration sources") {
    static fs_buf_t theme_bytes;
    static source_fixture f;
    static cleartty_config config, before;
    static cleartty_config_source *source,*clone;
    static cleartty_config_diagnostic error;
    static tstr input;
    static cleartty_terminal hint_terminal;
    static cleartty_regex_snapshot *hint_snapshot;
    static cleartty_hint_plan hint_plan;
    before_each() {
        f = (source_fixture){.count = 1u, .bounds_correct = true};
        f.entries[0] = (source_entry){"root.ini", "/cfg/root.ini", "[font]\nfamily=Old", 1u, 0u};
        cleartty_config_defaults(&config); config.generation = 77; before = config;
    }
    after_each() {
        cleartty_hint_plan_reset(&hint_plan);cleartty_regex_snapshot_destroy(hint_snapshot);hint_snapshot=NULL;cleartty_terminal_destroy(&hint_terminal);
        fs_buf_free(&theme_bytes);
        cleartty_config_source_destroy(source); source = NULL;
        cleartty_config_source_destroy(clone); clone = NULL;
        cleartty_config_diagnostic_destroy(&error);
        tstr_free(input); input = NULL;
    }
    it("composes both explicit system themes and main overrides without choosing an OS default") {
        f.count = 4u;
        f.entries[0].text = "[font]\nfamily=Consolas\n[app]\ninclude=child.ini\n[colors]\nforeground=\"#abcdef\"\n";
        f.entries[1] = (source_entry){"child.ini","/cfg/sub/child.ini",
            "[app]\ntheme_light=day.ini\ntheme_dark=night.ini\n",2u,0u};
        f.entries[2] = (source_entry){"day.ini","/cfg/sub/day.ini","[colors]\nbackground=\"#eeeeee\"\nforeground=\"#010101\"\n[palette]\ncolor1=\"#aabbcc\"\n",3u,0u};
        f.entries[3] = (source_entry){"night.ini","/cfg/sub/night.ini","[colors]\nbackground=\"#111111\"\nforeground=\"#fefefe\"\n",4u,0u};
        f.parent_check_name = "night.ini"; f.parent_expected = "/cfg/sub/child.ini";
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"),1,source_read,&f,&config,&source,&error),CLEARTTY_OK);
        check_true(f.parent_matched); check_equal(f.reads,(size_t)4u);
        check_equal(cleartty_config_source_file_count(source),(size_t)4u);
        check_equal(config.colors.background,before.colors.background);
        cleartty_colors_config colors; cleartty_palette_config palette;
        check_equal(cleartty_config_source_theme(source,false,&colors,&palette),CLEARTTY_OK);
        check_equal(colors.background,UINT32_C(0xeeeeeeff)); check_equal(colors.foreground,UINT32_C(0xabcdefff));
        check_equal(palette.color1,UINT32_C(0xaabbccff));
        check_equal(cleartty_config_source_theme(source,true,&colors,&palette),CLEARTTY_OK);
        check_equal(colors.background,UINT32_C(0x111111ff)); check_equal(colors.foreground,UINT32_C(0xabcdefff));
        check_equal(palette.color1,before.palette.color1);
        size_t reads = f.reads; f.count = 0u;
        cleartty_config child;
        check_equal(cleartty_config_source_clone(cleartty_heap_allocator(),source,2,&child,&clone),CLEARTTY_OK);
        cleartty_config_source_destroy(source); source = NULL;
        check_equal(f.reads,reads); check_true(vstr_eq(child.app.theme_dark,vstr_from_cstr("night.ini")));
        check_equal(cleartty_config_source_theme(clone,false,&colors,&palette),CLEARTTY_OK);
        check_equal(colors.background,UINT32_C(0xeeeeeeff));
        check_equal(cleartty_config_source_theme(clone,true,&colors,&palette),CLEARTTY_OK);
        check_equal(colors.background,UINT32_C(0x111111ff));
    }
    static const char *bad_system_theme_fields[] = {
        "theme_light=light.ini", "theme_dark=dark.ini",
        "theme=dark.ini\ntheme_light=light.ini\ntheme_dark=dark.ini"};
    for (size_t i = 0u; i < 3u; ++i) {
    it("rejects incomplete or conflicting system theme selectors case=%zu",i) {
        input = tstr_format("[font]\nfamily=Consolas\n[app]\n{}\n",bad_system_theme_fields[i]); check_not_null(input);
        f.entries[0].text = input;
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"),1,source_read,&f,&config,&source,&error),CLEARTTY_INVALID_DATA);
        check_equal(&config,&before,sizeof(config)); check_null(source); check_equal(f.reads,(size_t)1u);
    }
    }
    for (unsigned failure = 0u; failure < 3u; ++failure) {
    it("validates the unselected alternative and preserves outputs on theme errors case=%u",failure) {
        f.count = failure == 0u ? 2u : 3u;
        f.entries[0].text = "[font]\nfamily=Consolas\n[app]\ntheme_light=day.ini\ntheme_dark=night.ini\n";
        f.entries[1] = (source_entry){"day.ini","/cfg/day.ini","[colors]\nbackground=\"#eeeeee\"\n",2u,0u};
        f.entries[2] = (source_entry){"night.ini","/cfg/night.ini",failure == 1u ? "[colors]\nbackground=bad\n" : "[app]\ncommand=cmd.exe\n",3u,0u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"),1,source_read,&f,&config,&source,&error),failure == 0u ? CLEARTTY_IO_ERROR : CLEARTTY_INVALID_DATA);
        check_null(source); check_equal(&config,&before,sizeof(config));
        check_true(vstr_eq(error.path,vstr_from_cstr(failure == 0u ? "/cfg/root.ini" : "/cfg/night.ini")));
    }
    }
    it("preserves variant query outputs for fixed sources and bad arguments") {
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"),1,source_read,&f,&config,&source,&error),CLEARTTY_OK);
        cleartty_colors_config colors = before.colors; cleartty_palette_config palette = before.palette;
        check_equal(cleartty_config_source_theme(source,false,&colors,&palette),CLEARTTY_INVALID_STATE);
        check_equal(cleartty_config_source_theme(NULL,true,&colors,&palette),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_config_source_theme(source,false,NULL,&palette),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_config_source_theme(source,false,&colors,NULL),CLEARTTY_INVALID_ARGUMENT);
        check_equal(&colors,&before.colors,sizeof(colors)); check_equal(&palette,&before.palette,sizeof(palette));
    }
    it("owns named hint includes across theme composition clone and original source destruction") {
        f.count=3u;
        f.entries[0].text="[font]\nfamily=Consolas\n[app]\ntheme=dark.ini\n" HINT_FILES "include=child.ini\n";
        f.entries[1]=(source_entry){"child.ini","/cfg/child.ini","[hint.FILES]\naction=open\ntarget=0\n",2u,0u};
        f.entries[2]=(source_entry){"dark.ini","/cfg/dark.ini","[colors]\nbackground=\"#102030\"\n",3u,0u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"),1,source_read,&f,&config,&source,&error),CLEARTTY_OK);
        check_equal(cleartty_config_hint_count(source),(size_t)1u);check_equal(f.reads,(size_t)3u);
        const cleartty_hint_rule *rule;
        check_equal(cleartty_config_hint_at(source,0u,&rule),CLEARTTY_OK);check_true(vstr_eq(rule->config.id,vstr_from_cstr("files")));
        check_equal(rule->action,CLEARTTY_HINT_OPEN);check_equal(rule->target,(size_t)0u);check_equal(rule->captures,(size_t)2u);
        check_equal(cleartty_config_source_clone(cleartty_heap_allocator(),source,2,&config,&clone),CLEARTTY_OK);
        cleartty_config_source_destroy(source);source=NULL;
        check_equal(cleartty_config_hint_at(clone,0u,&rule),CLEARTTY_OK);check_equal(rule->limits.matches,(size_t)64u);
        check_true(vstr_eq(rule->config.pattern,vstr_from_cstr("([^:]+):([0-9]+)")));
        check_equal(config.colors.background,UINT32_C(0x102030ff));
    }
    it("uses the shipped hint catalogue to retain complete Windows and POSIX file line column captures") {
        check_equal(fs_read_file(CLEARTTY_HINTS_PATH,&theme_bytes),0);
        f.count=2u;f.entries[0].text="[font]\nfamily=Consolas\ninclude=selected.ini\n";
        f.entries[1]=(source_entry){"selected.ini","/cfg/selected.ini",theme_bytes.base,2u,0u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"),1,source_read,&f,&config,&source,&error),CLEARTTY_OK);
        check_equal(cleartty_config_hint_count(source),(size_t)2u);const cleartty_hint_rule *rule;
        check_equal(cleartty_config_hint_at(source,1u,&rule),CLEARTTY_OK);check_equal(rule->captures,(size_t)4u);
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(),&hint_terminal,3u,80u,1u),CLEARTTY_OK);
        const char output[]="C:/work/a.c:12:3\r\n/tmp/b.c:4:5";
        check_equal(cleartty_terminal_feed(&hint_terminal,(const uint8_t *)output,sizeof(output)-1u),CLEARTTY_OK);
        check_equal(cleartty_screen_regex_snapshot(cleartty_heap_allocator(),&hint_terminal.screen,rule->pattern,rule->pattern_length,
            0u,2u,rule->limits,&hint_snapshot),CLEARTTY_OK);
        check_equal(cleartty_regex_snapshot_count(hint_snapshot),(size_t)2u);const cleartty_regex_target *target;
        check_equal(cleartty_regex_snapshot_at(hint_snapshot,0u,&target),CLEARTTY_OK);
        check_true(vstr_eq(target->text[1],vstr_from_cstr("C:/work/a.c")));check_true(vstr_eq(target->text[3],vstr_from_cstr("12")));
        check_true(vstr_eq(target->text[4],vstr_from_cstr("3")));vstr empty={0};
        check_equal(cleartty_hint_plan_create(cleartty_heap_allocator(),rule,target->text,empty,&hint_plan),CLEARTTY_OK);check_equal(hint_plan.target.bytes.data,"C:/work/a.c");
        check_equal(cleartty_regex_snapshot_at(hint_snapshot,1u,&target),CLEARTTY_OK);check_equal(target->text[2].len,(size_t)0u);
        check_true(vstr_eq(target->text[1],vstr_from_cstr("/tmp/b.c")));check_true(vstr_eq(target->text[3],vstr_from_cstr("4")));
    }
    it("reports a winning hint error in its defining included file and preserves previous outputs") {
        f.count=2u;f.entries[0].text="[font]\nfamily=Consolas\n" HINT_FILES "include=child.ini\n";
        f.entries[1]=(source_entry){"child.ini","/cfg/child.ini","[hint.files]\nwork=0\n",2u,0u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"),1,source_read,&f,&config,&source,&error),CLEARTTY_INVALID_DATA);
        check_null(source);check_equal(config.generation,77);check_equal(error.path.data,"/cfg/child.ini");
        check_equal(error.line,(size_t)2u);check_equal(error.token.data,"work");
    }
    it("rejects unknown hint fields malformed IDs and missing required policy") {
        f.entries[0].text="[font]\nfamily=Consolas\n[hint.files]\nunknown=true\n";
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"),1,source_read,&f,&config,&source,&error),CLEARTTY_INVALID_DATA);
        check_equal(error.kind,CLEARTTY_CONFIG_ERROR_UNKNOWN_KEY);cleartty_config_diagnostic_destroy(&error);
        f.entries[0].text="[font]\nfamily=Consolas\n[hint.bad.id]\n";
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"),1,source_read,&f,&config,&source,&error),CLEARTTY_INVALID_DATA);
        cleartty_config_diagnostic_destroy(&error);f.entries[0].text="[font]\nfamily=Consolas\n[hint.files]\nsource=regex\n";
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"),1,source_read,&f,&config,&source,&error),CLEARTTY_INVALID_DATA);
        check_equal(error.token.data,"action");check_null(source);check_equal(config.generation,77);
    }
    it("rejects hints in a theme rather than accepting non-color policy there") {
        f.count=2u;f.entries[0].text="[font]\nfamily=Consolas\n[app]\ntheme=dark.ini\n";
        f.entries[1]=(source_entry){"dark.ini","/cfg/dark.ini",HINT_FILES,2u,0u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"),1,source_read,&f,&config,&source,&error),CLEARTTY_INVALID_DATA);
        check_equal(error.kind,CLEARTTY_CONFIG_ERROR_UNKNOWN_SECTION);check_equal(error.path.data,"/cfg/dark.ini");check_null(source);
    }
    it("rejects invalid hint values even when a later assignment would override them") {
        f.entries[0].text="[font]\nfamily=Consolas\n" HINT_FILES "work=0\nwork=65536\n";
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"),1,source_read,&f,&config,&source,&error),CLEARTTY_INVALID_DATA);
        check_equal(error.token.data,"work");check_null(source);
    }
    it("bounds the hint catalogue and rejects the seventeenth declaration without publishing") {
        input=tstr_dup("[font]\nfamily=Consolas\n");check_not_null(input);
        for(size_t i=0u;i<CLEARTTY_HINT_MAX_RULES;++i) {
            tstr next=tstr_format("{}[hint.r{}]\nsource=hyperlink\naction=copy\ntarget=0\nalphabet=ab\nmatches=64\n",input,i);
            check_not_null(next);tstr_free(input);input=next;
        }
        f.entries[0].text=input;
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"),1,source_read,&f,&config,&source,&error),CLEARTTY_OK);
        check_equal(cleartty_config_hint_count(source),(size_t)CLEARTTY_HINT_MAX_RULES);cleartty_config_source_destroy(source);source=NULL;
        tstr next=tstr_cat(input,"[hint.overflow]\n");check_not_null(next);input=next;f.entries[0].text=input;
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"),1,source_read,&f,&config,&source,&error),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(source);check_equal(error.kind,CLEARTTY_CONFIG_ERROR_RANGE);
    }
    it("replays and clones explicit OSC52 permissions without retaining source storage") {
        f.count = 2u;
        f.entries[0].text = "[font]\nfamily=Consolas\n[clipboard]\nosc52_read=true\ninclude=policy.ini\nosc52_read=false\n";
        f.entries[1] = (source_entry){"policy.ini","/cfg/policy.ini","[clipboard]\nosc52_write=true\n",2u,0u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"),1,source_read,&f,&config,&source,&error),CLEARTTY_OK);
        check_false(config.clipboard.osc52_read); check_true(config.clipboard.osc52_write);
        check_equal(cleartty_config_source_clone(cleartty_heap_allocator(),source,2,&config,&clone),CLEARTTY_OK);
        before = config; /* Both value views now borrow the surviving clone. */
        cleartty_config_source_destroy(source); source = NULL;
        check_false(config.clipboard.osc52_read); check_true(config.clipboard.osc52_write);
        vstr field = vstr_from_cstr("untouched");
        check_equal(cleartty_config_check_reload(&before,&config,&field),CLEARTTY_OK);
        config.clipboard.osc52_read = true;
        check_equal(cleartty_config_check_reload(&before,&config,&field),CLEARTTY_INVALID_STATE);
        check_true(vstr_eq(field,vstr_from_cstr("clipboard.osc52_read")));
    }
    it("owns independent defining paths for all configured style files through include clone and replay") {
        f.count = 2u;
        f.entries[0].text = "[font]\nfamily=Consolas\nbold_file=root-bold.ttf\ninclude=styles.ini\nitalic_file=root-italic.ttf\n";
        f.entries[1] = (source_entry){"styles.ini","/cfg/sub/styles.ini",
            "[font]\nbold_file=sub-bold.ttf\nitalic_file=sub-italic.ttf\nbold_italic_file=sub-both.ttf\nfallback_file=symbols.ttf\n",2u,0u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"),1,source_read,&f,&config,&source,&error),CLEARTTY_OK);
        check_true(vstr_eq(config.font.bold_file,vstr_from_cstr("sub-bold.ttf")));
        check_true(vstr_eq(config.font.italic_file,vstr_from_cstr("root-italic.ttf")));
        check_equal(cleartty_config_font_style_origin(source,1u),"/cfg/sub/styles.ini");
        check_equal(cleartty_config_font_style_origin(source,2u),"/cfg/root.ini");
        check_equal(cleartty_config_font_style_origin(source,3u),"/cfg/sub/styles.ini");
        check_null(cleartty_config_font_style_origin(source,0u)); check_null(cleartty_config_font_style_origin(source,4u));
        check_equal(cleartty_config_source_clone(cleartty_heap_allocator(),source,2,&config,&clone),CLEARTTY_OK);
        cleartty_config_source_destroy(source); source = NULL;
        check_true(vstr_eq(config.font.bold_italic_file,vstr_from_cstr("sub-both.ttf")));
        check_true(vstr_eq(config.font.fallback_file,vstr_from_cstr("symbols.ttf")));
        check_equal(cleartty_config_font_fallback_origin(clone),"/cfg/sub/styles.ini");
        check_equal(cleartty_config_font_style_origin(clone,1u),"/cfg/sub/styles.ini");
        check_equal(cleartty_config_font_style_origin(clone,2u),"/cfg/root.ini");
    }
    static const struct { const char *name; uint32_t background, foreground, red, blue; } themes[] = {
        {"dark",0x1e1e2effu,0xcdd6f4ffu,0xf38ba8ffu,0x89b4faffu},
        {"solarized-dark",0x002b36ffu,0x839496ffu,0xdc322fffu,0x268bd2ffu},
        {"solarized-light",0xfdf6e3ffu,0x586e75ffu,0xdc322fffu,0x268bd2ffu},
        {"onedark",0x282c34ffu,0xabb2bfffu,0xe06c75ffu,0x61afefffu},
        {"nord",0x2e3440ffu,0xd8dee9ffu,0xbf616affu,0x81a1c1ffu},
        {"dracula",0x282a36ffu,0xf8f8f2ffu,0xff5555ffu,0xbd93f9ffu},
        {"gruvbox-dark",0x282828ffu,0xebdbb2ffu,0xcc241dffu,0x458588ffu}
    };
    for (size_t theme = 0u; theme < sizeof(themes)/sizeof(*themes); ++theme) {
    it("loads a complete bundled palette through the actual INI theme layer theme=%s", themes[theme].name) {
        input = tstr_format("{}/{}.ini", CLEARTTY_THEME_DIR, themes[theme].name); check_not_null(input);
        check_equal(fs_read_file(input, &theme_bytes), 0);
        f.count = 2u;
        f.entries[0].text = "[font]\nfamily=Old\n[app]\ntheme=selected.ini";
        f.entries[1] = (source_entry){"selected.ini", "/cfg/selected.ini", theme_bytes.base, 2u, 0u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f,
            &config, &source, &error), CLEARTTY_OK);
        fs_buf_free(&theme_bytes);
        check_equal(config.colors.background, themes[theme].background);
        check_equal(config.colors.foreground, themes[theme].foreground);
        check_equal(config.palette.color1, themes[theme].red); check_equal(config.palette.color4, themes[theme].blue);
        const cmeta_data_struct_shape *shape = cleartty_palette_config_data()->shape;
        check_equal(shape->field_count, (size_t)16u);
        for (size_t i = 0u; i < shape->field_count; ++i) {
            uint32_t color;
            memcpy(&color, (const unsigned char *)&config.palette+cmeta_data_struct_field(shape,i)->offset, sizeof(color));
            check_equal(color & 255u, 255u);
        }
    }
    }
    it("uses iniparser names quotes comments and a UTF-8 BOM on the owning path") {
        f.entries[0].text = "\xef\xbb\xbf; daily settings\r\n[ FoNT ] ; primary face\r\n"
            "FAMILY = 'SimSun' # selected explicitly\r\nLIGATURES=\"false\"\r\n"
            "[COLORS]\r\nBACKGROUND = \"#101820\" ; RGB\r\n"
            "[APP]\r\nDEFAULT_PROFILE=WoRk\r\n[PROFILE.Work]\r\n"
            "COMMAND='cmd.exe /d'\r\nDIRECTORY=C:/work\r\nTITLE=\"Work #1; Shell\"";
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f,
            &config, &source, &error), CLEARTTY_OK);
        check_true(vstr_eq(config.font.family, vstr_from_cstr("SimSun")));
        check_false(config.font.ligatures); check_equal(config.colors.background, UINT32_C(0x101820ff));
        const cleartty_profile_config *profile = NULL;
        check_equal(cleartty_config_profile_at(source, 0u, &profile), CLEARTTY_OK);
        check_true(vstr_eq(profile->id, vstr_from_cstr("work")));
        check_true(vstr_eq(profile->title, vstr_from_cstr("Work #1; Shell")));
        check_true(vstr_eq(profile->command, vstr_from_cstr("cmd.exe /d")));
    }
    it("treats an unquoted RGB prefix as an INI comment and reports its actual source") {
        f.entries[0].text = "[font]\nfamily=SimSun\n[colors]\nbackground=#123456";
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f,
            &config, &source, &error), CLEARTTY_INVALID_DATA);
        check_null(source); check_equal(error.path.data, "/cfg/root.ini");
        check_equal(error.line, (size_t)4u); check_equal(error.kind, CLEARTTY_CONFIG_ERROR_INVALID_VALUE);
        check_equal(memcmp(&config, &before, sizeof(config)), 0);
    }
    for (unsigned excess = 0u; excess < 2u; ++excess) {
    it("bounds physical INI lines before lexing including comments excess=%u", excess) {
        const char prefix[] = "[font]\nfamily=SimSun\n";
        size_t head = sizeof(prefix)-1u;
        input = tstr_new_len(NULL, head+CLEARTTY_CONFIG_MAX_LINE_BYTES+excess); check_not_null(input);
        memcpy(input, prefix, head);
        memset(input+head, '#', CLEARTTY_CONFIG_MAX_LINE_BYTES+excess); f.entries[0].text = input;
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f,
            &config, &source, &error), excess != 0u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK);
        if (excess != 0u) {
            check_equal(error.line, (size_t)3u); check_equal(error.kind, CLEARTTY_CONFIG_ERROR_RANGE);
            check_null(source); check_equal(memcmp(&config, &before, sizeof(config)), 0);
        }
    }
    }
    it("retains explicit Session and tab limits across immutable source clone and snapshot replay") {
        f.entries[0].text = "[font]\nfamily=Old\n[limits]\nsessions_max=18446744073709551615\ntabs_max=9\nruntime_threads_max=18446744073709551615\npanes_per_tab_max=16";
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f, &config, &source, &error), CLEARTTY_OK);
        check_equal(config.limits.sessions_max, UINT64_MAX);
        check_equal(config.limits.tabs_max, UINT64_C(9));
        check_equal(config.limits.runtime_threads_max, UINT64_MAX);
        f.entries[0].text = "[font]\nfamily=Changed\n[limits]\nsessions_max=1";
        cleartty_config copy;
        check_equal(cleartty_config_source_clone(cleartty_heap_allocator(),source, 2, &copy, &clone), CLEARTTY_OK);
        check_equal(copy.limits.sessions_max, UINT64_MAX); check_equal(f.reads, (size_t)1u);
        check_equal(copy.limits.tabs_max, UINT64_C(9));
        check_equal(copy.limits.runtime_threads_max, UINT64_MAX);
    }
    it("composes a theme below main overrides and clones all layers without another read") {
        f.count = 4u; f.parent_check_name = "night.ini"; f.parent_expected = "/cfg/sub/app.ini";
        f.entries[0].text = "[colors]\nbackground=\"#123456\"\ninclude=app.ini\n[palette]\ncolor0=\"#000001\"";
        f.entries[1] = (source_entry){"app.ini", "/cfg/sub/app.ini",
            "[app]\ntheme=night.ini\n[font]\nfamily=SimSun\n[profile.work]\ncommand=shell\ndirectory=.\ntitle=Work", 2u, 0u};
        f.entries[2] = (source_entry){"night.ini", "/cfg/sub/night.ini",
            "[colors]\nbackground=\"#101010\"\nforeground=\"#abcdef\"\ninclude=accents.ini\n[palette]\ncolor0=\"#ffffff\"", 3u, 0u};
        f.entries[3] = (source_entry){"accents.ini", "/cfg/sub/accents.ini", "[palette]\ncolor1=\"#ff0001\"", 4u, 0u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f, &config, &source, &error), CLEARTTY_OK);
        check_true(f.parent_matched); check_true(f.bounds_correct); check_equal(f.reads, (size_t)4u);
        check_equal(config.colors.background, UINT32_C(0x123456ff)); check_equal(config.colors.foreground, UINT32_C(0xabcdefff));
        check_equal(config.palette.color0, UINT32_C(0x000001ff)); check_equal(config.palette.color1, UINT32_C(0xff0001ff));
        check_equal(cleartty_config_profile_count(source), (size_t)1u); check_true(vstr_eq(config.app.theme, vstr_from_cstr("night.ini")));
        check_equal(cleartty_config_source_file_count(source), (size_t)4u);
        const cleartty_config_file *file;
        check_equal(cleartty_config_source_file_at(source, 2u, &file), CLEARTTY_OK); check_equal(file->path.data, "/cfg/sub/night.ini");
        f.entries[2].text = "invalid changed disk content";
        check_equal(cleartty_config_source_clone(cleartty_heap_allocator(),source, 2, &config, &clone), CLEARTTY_OK);
        cleartty_config_source_destroy(source); source = NULL;
        check_equal(f.reads, (size_t)4u); check_equal(config.generation, 2);
        check_equal(config.colors.foreground, UINT32_C(0xabcdefff)); check_equal(config.palette.color1, UINT32_C(0xff0001ff));
        check_true(vstr_eq(config.font.family, vstr_from_cstr("SimSun")));
        const cleartty_profile_config *profile;
        check_equal(cleartty_config_profile_at(clone, 0u, &profile), CLEARTTY_OK); check_equal(profile->directory_origin, "/cfg/sub/app.ini");
    }
    for (unsigned kind = 0u; kind < 4u; ++kind) {
    it("rejects malformed or non-color theme settings even when the main layer overrides them, kind=%u", kind) {
        const char *invalid[] = {"[colors]\nforeground=bad", "[font]\nfamily=Other", "[app]\ntheme=another.ini",
            "[profile.work]\ncommand=shell\ndirectory=.\ntitle=Work"};
        f.count = 2u; f.entries[0].text = "[font]\nfamily=SimSun\n[app]\ntheme=night.ini\n[colors]\nforeground=\"#ffffff\"";
        f.entries[1] = (source_entry){"night.ini", "/cfg/night.ini", invalid[kind], 2u, 0u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 2, source_read, &f, &config, &source, &error), CLEARTTY_INVALID_DATA);
        check_null(source); check_equal(memcmp(&config, &before, sizeof(config)), 0);
        check_equal(error.path.data, "/cfg/night.ini"); check_true(error.line > 0u);
    }
    }
    it("loads only the winning theme selection and admits effective live color reloads") {
        f.count = 3u;
        f.entries[0].text = "[font]\nfamily=SimSun\n[app]\ntheme=not-selected.ini\ninclude=app.ini";
        f.entries[1] = (source_entry){"app.ini", "/cfg/app.ini", "[app]\ntheme=night.ini", 2u, 0u};
        f.entries[2] = (source_entry){"night.ini", "/cfg/night.ini", "[colors]\nbackground=\"#102030\"", 3u, 0u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f, &config, &source, &error), CLEARTTY_OK);
        check_equal(f.reads, (size_t)3u); check_true(vstr_eq(config.app.theme, vstr_from_cstr("night.ini")));
        cleartty_config changed = config; vstr field = vstr_from_cstr("untouched");
        changed.app.theme = vstr_from_cstr("same-colors.ini");
        check_equal(cleartty_config_check_reload(&config, &changed, &field), CLEARTTY_OK);
        changed.colors.background = UINT32_C(0x112233ff);
        check_equal(cleartty_config_check_reload(&config, &changed, &field), CLEARTTY_OK);
        check_true(vstr_eq(field, vstr_from_cstr("untouched")));
    }
    it("reports a selected missing theme without searching another source") {
        f.entries[0].text = "[font]\nfamily=SimSun\n[app]\ntheme=missing.ini";
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f, &config, &source, &error), CLEARTTY_IO_ERROR);
        check_equal(f.reads, (size_t)2u); check_null(source); check_equal(error.path.data, "/cfg/root.ini");
        check_equal(error.line, (size_t)4u); check_equal(error.token.data, "missing.ini");
        check_equal(memcmp(&config, &before, sizeof(config)), 0);
    }
    it("rejects a selected theme that aliases the active root by physical identity") {
        f.count = 2u; f.entries[0].text = "[font]\nfamily=SimSun\n[app]\ntheme=night.ini";
        f.entries[1] = (source_entry){"night.ini", "/cfg/alias.ini", "[colors]\nbackground=\"#010203\"", 1u, 0u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f, &config, &source, &error), CLEARTTY_INVALID_DATA);
        check_equal(error.kind, CLEARTTY_CONFIG_ERROR_INCLUDE_CYCLE); check_null(source);
    }
    it("charges theme reads against the same main include file budget") {
        f.count = CLEARTTY_CONFIG_MAX_FILES + 1u;
        static char names[CLEARTTY_CONFIG_MAX_FILES][24], paths[CLEARTTY_CONFIG_MAX_FILES][40];
        input = tstr_dup("[font]\nfamily=SimSun\n[app]\ntheme=night.ini\n"); check_not_null(input);
        for (size_t i = 1u; i < CLEARTTY_CONFIG_MAX_FILES; ++i) {
            check_true(fmt(names[i], sizeof(names[i]), "part{}.ini", i) > 0);
            check_true(fmt(paths[i], sizeof(paths[i]), "/cfg/part{}.ini", i) > 0);
            f.entries[i] = (source_entry){names[i], paths[i], "# empty", (uint64_t)i+1u, 0u};
            tstr appended = tstr_append_format(input, "include={}\n", names[i]); check_not_null(appended); input = appended;
        }
        f.entries[0].text = input;
        f.entries[CLEARTTY_CONFIG_MAX_FILES] = (source_entry){"night.ini", "/cfg/night.ini", "[colors]\nbackground=\"#010203\"", 99u, 0u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f, &config, &source, &error), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(f.reads, (size_t)CLEARTTY_CONFIG_MAX_FILES); check_null(source);
        check_equal(error.kind, CLEARTTY_CONFIG_ERROR_INCLUDE_LIMIT);
    }
    it("owns application text and defining paths independently through source clone") {
        f.count = 2u;
        f.entries[0].text = "include=app.ini\n[font]\nfamily=SimSun";
        f.entries[1] = (source_entry){"app.ini", "/cfg/nested/app.ini", "[app]\ncommand=\"shell --interactive\"\nkeybinds=\"keys.ini\"\n[cursor]\nstyle=5\nblink_interval_ms=73\n[colors]\nbackground=\"#123456\"", 2u, 0u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f, &config, &source, &error), CLEARTTY_OK);
        check_true(vstr_eq(config.app.command, vstr_from_cstr("shell --interactive")));
        check_true(vstr_eq(config.app.keybinds, vstr_from_cstr("keys.ini")));
        check_equal(cleartty_config_keybinds_origin(source), "/cfg/nested/app.ini");
        cleartty_config copy;
        check_equal(cleartty_config_source_clone(cleartty_heap_allocator(),source, 2, &copy, &clone), CLEARTTY_OK);
        cleartty_config_source_destroy(source); source = NULL;
        check_true(vstr_eq(copy.app.command, vstr_from_cstr("shell --interactive")));
        check_true(vstr_eq(copy.app.keybinds, vstr_from_cstr("keys.ini")));
        check_equal(cleartty_config_keybinds_origin(clone), "/cfg/nested/app.ini");
        check_equal(copy.cursor.style, 5); check_equal(copy.cursor.blink_interval_ms, 73);
        check_equal(copy.colors.background, UINT32_C(0x123456ff));
    }
    it("validates a configured default profile before publishing even when a base command is present") {
        f.entries[0].text = "[font]\nfamily=SimSun\n[app]\ndefault_profile=blue\n[profile.blue]\ncommand=shell\ndirectory=.\ntitle=Blue";
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f, &config, &source, &error), CLEARTTY_OK);
        check_true(vstr_eq(config.app.default_profile, vstr_from_cstr("blue")));
        cleartty_config_source_destroy(source); source = NULL; before = config;
        f.entries[0].text = "[font]\nfamily=SimSun\n[app]\ndefault_profile=missing";
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 2, source_read, &f, &config, &source, &error), CLEARTTY_INVALID_DATA);
        check_null(source); check_equal(error.path.data, "/cfg/root.ini"); check_equal(error.line, (size_t)4u); check_equal(error.token.data, "missing");
        check_equal(config.generation, before.generation); cleartty_config_diagnostic_destroy(&error);
        f.entries[0].text = "[font]\nfamily=SimSun\n[app]\ncommand=shell\ndefault_profile=missing";
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 2, source_read, &f, &config, &source, &error), CLEARTTY_INVALID_DATA);
        check_null(source); check_equal(error.kind, CLEARTTY_CONFIG_ERROR_INVALID_VALUE);
    }
    it("replays an exported ordered source graph without retaining its storage") {
        f.count = 2u;
        f.entries[0].text = "include=font.ini\n[surface]\ncols=93\ninclude=font.ini";
        f.entries[1] = (source_entry){"font.ini", "/cfg/fonts/font.ini", "[font]\nfile=Face.ttf", 2u, 1u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 8, source_read, &f, &config, &source, &error), CLEARTTY_OK);
        check_equal(cleartty_config_source_file_count(source), (size_t)3u);
        cleartty_config_file files[3];
        for (size_t i = 0u; i < 3u; ++i) {
            const cleartty_config_file *file;
            check_equal(cleartty_config_source_file_at(source, i, &file), CLEARTTY_OK);
            files[i] = *file; /* Synchronous read-only borrows. */
        }
        cleartty_config copy;
        check_equal(cleartty_config_source_replay(cleartty_heap_allocator(),files, 3u, 9, &copy, &clone), CLEARTTY_OK);
        check_equal(f.reads, (size_t)3u);
        cleartty_config_source_destroy(source); source = NULL;
        check_equal(copy.generation, 9); check_equal(copy.surface.cols, 93);
        check_true(vstr_eq(copy.font.file, vstr_from_cstr("Face.ttf")));
        check_equal(strcmp(cleartty_config_font_origin(clone), "/cfg/fonts/font.ini"), 0);
    }
    it("rejects missing or extra replay records and preserves outputs") {
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 8, source_read, &f, &config, &source, &error), CLEARTTY_OK);
        const cleartty_config_file *file;
        check_equal(cleartty_config_source_file_at(source, 0u, &file), CLEARTTY_OK);
        cleartty_config_file files[] = {*file, *file};
        check_equal(cleartty_config_source_replay(cleartty_heap_allocator(),files, 2u, 9, &before, &clone), CLEARTTY_INVALID_DATA);
        check_equal(before.generation, 77); check_null(clone);
        input = tstr_dup("include=missing.ini"); check_not_null(input);
        files[0].text = tstr_to_v(input);
        check_equal(cleartty_config_source_replay(cleartty_heap_allocator(),files, 1u, 9, &before, &clone), CLEARTTY_INVALID_DATA);
        check_equal(before.generation, 77); check_null(clone);
        const cleartty_config_file *unchanged = file;
        check_equal(cleartty_config_source_file_at(source, 1u, &unchanged), CLEARTTY_INVALID_ARGUMENT);
        check_true(unchanged == file);
    }
    it("owns named profiles with ordered includes file-local sections and independent cloned origins") {
        f.count = 2u;
        f.entries[0].text = "[font]\nfamily=Old\n[profile.Dev]\ncommand=old\ndirectory=.\ntitle=Development\ninclude=sub.ini\ncommand=final\n[profile.prod]\ncommand=cmd.exe /d\ndirectory=C:\\work\ntitle=Production";
        f.entries[1] = (source_entry){"sub.ini", "/cfg/sub/sub.ini", "[profile.Dev]\ndirectory=\"../work tree\"\ntitle=\"开发\"", 2u, 0u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 3, source_read, &f, &config, &source, &error), CLEARTTY_OK);
        check_equal(cleartty_config_profile_count(source), (size_t)2u);
        const cleartty_profile_config *profile;
        check_equal(cleartty_config_profile_at(source, 0u, &profile), CLEARTTY_OK);
        check_true(vstr_eq(profile->id, vstr_from_cstr("dev")));
        check_true(vstr_eq(profile->command, vstr_from_cstr("final")));
        check_true(vstr_eq(profile->directory, vstr_from_cstr("../work tree")));
        check_equal(strcmp(profile->directory_origin, "/cfg/sub/sub.ini"), 0);
        check_true(vstr_eq(profile->title, vstr_from_cstr("\xe5\xbc\x80\xe5\x8f\x91")));
        size_t reads = f.reads; f.count = 0u;
        cleartty_config child; check_equal(cleartty_config_source_clone(cleartty_heap_allocator(),source, 4, &child, &clone), CLEARTTY_OK);
        check_equal(f.reads, reads);
        const cleartty_profile_config *copy; check_equal(cleartty_config_profile_at(clone, 0u, &copy), CLEARTTY_OK);
        check_true(copy->command.data != profile->command.data); check_true(copy->directory_origin != profile->directory_origin);
        cleartty_config_source_destroy(source); source = NULL;
        check_true(vstr_eq(copy->command, vstr_from_cstr("final")));
        check_equal(strcmp(copy->directory_origin, "/cfg/sub/sub.ini"), 0);
        check_equal(cleartty_config_profile_at(clone, 1u, &copy), CLEARTTY_OK);
        check_true(vstr_eq(copy->directory, vstr_from_cstr("C:\\work")));
    }
    for (unsigned missing = 0u; missing < 3u; ++missing) {
    it("rejects every incomplete profile even when it is never selected missing=%u", missing) {
        const char *fields[] = {"directory=.\ntitle=Dev", "command=cmd.exe\ntitle=Dev", "command=cmd.exe\ndirectory=."};
        input = tstr_format("[font]\nfamily=Old\n[profile.dev]\n{}", fields[missing]); check_not_null(input);
        f.entries[0].text = input;
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f, &config, &source, &error), CLEARTTY_INVALID_DATA);
        check_equal(error.kind, CLEARTTY_CONFIG_ERROR_REQUIRED); check_equal(error.line, (size_t)3u);
        check_equal(strcmp(error.path.data, "/cfg/root.ini"), 0); check_null(source);
        check_equal(memcmp(&config, &before, sizeof(config)), 0);
        const char *keys[] = {"command", "directory", "title"}; check_equal(strcmp(error.token.data, keys[missing]), 0);
    }
    }
    const char *bad_profiles[] = {"[profile.]", "[profile.bad id]", "[profile.bad.id]",
        "[profile.abcdefghijklmnopqrstuvwxyz1234567]", "[profile.good]\nunknown=x",
        "[profile.good]\nid=x", "[profile.good]\ndirectory_origin=x", "[profile.good]\ncommand=\"a\\u0000b\"",
        "[profile.good]\ncommand=\"a\\nb\"", "[profile.good]\ncommand=\"\"",
        "[profile.good]\ntitle=abcdefghijklmnopqrstuvwxyz1234567"};
    for (size_t bad = 0u; bad < sizeof(bad_profiles)/sizeof(*bad_profiles); ++bad) {
    it("rejects invalid profile syntax identities fields strings and title bounds atomically case=%zu", bad) {
        input = tstr_format("[font]\nfamily=Old\n{}", bad_profiles[bad]); check_not_null(input); f.entries[0].text = input;
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f, &config, &source, &error), CLEARTTY_INVALID_DATA);
        check_null(source); check_equal(memcmp(&config, &before, sizeof(config)), 0); check_true(error.line >= 3u);
    }
    }
    for (unsigned excess = 0u; excess < 2u; ++excess) {
    it("admits exactly the bounded profile count and rejects overflow excess=%u", excess) {
        input = tstr_dup("[font]\nfamily=Old\n"); check_not_null(input);
        for (size_t i = 0u; i < CLEARTTY_CONFIG_MAX_PROFILES + excess; ++i) {
            tstr next = tstr_append_format(input, "[profile.p{}]\ncommand=cmd.exe /d\ndirectory=.\ntitle=Dev\n", i);
            check_not_null(next); input = next;
        }
        f.entries[0].text = input;
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f, &config, &source, &error), excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK);
        if (!excess) check_equal(cleartty_config_profile_count(source), (size_t)CLEARTTY_CONFIG_MAX_PROFILES);
        else { check_null(source); check_equal(memcmp(&config, &before, sizeof(config)), 0); check_equal(error.kind, CLEARTTY_CONFIG_ERROR_RANGE); }
    }
    }
    it("leaves profile output unchanged on bad queries and keeps flat parsing explicit") {
        const cleartty_profile_config *profile = (const cleartty_profile_config *)(uintptr_t)1u;
        check_equal(cleartty_config_profile_count(NULL), (size_t)0u);
        check_equal(cleartty_config_profile_at(NULL, 0u, &profile), CLEARTTY_INVALID_ARGUMENT);
        check_true(profile == (const cleartty_profile_config *)(uintptr_t)1u);
        f.entries[0].text = "[font]\nfamily=Old\n[profile.a]\ncommand=cmd.exe /d\ndirectory=.\ntitle=A";
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f, &config, &source, &error), CLEARTTY_OK);
        check_equal(cleartty_config_profile_at(source, 1u, &profile), CLEARTTY_INVALID_ARGUMENT);
        check_true(profile == (const cleartty_profile_config *)(uintptr_t)1u);
        check_equal(cleartty_config_profile_at(source, 0u, NULL), CLEARTTY_INVALID_ARGUMENT);
    }
    for (unsigned supplementary = 0u; supplementary < 2u; ++supplementary) for (unsigned excess = 0u; excess < 2u; ++excess) {
    it("counts native title units exactly for BMP and supplementary Unicode supplementary=%u excess=%u", supplementary, excess) {
        input = tstr_dup("[font]\nfamily=Old\n[profile.unicode]\ncommand=cmd.exe /d\ndirectory=.\ntitle="); check_not_null(input);
        unsigned count = (supplementary ? 16u : 32u) + excess;
        for (unsigned i = 0u; i < count; ++i) {
            tstr next = tstr_append_format(input, "{}", supplementary ? "\xf0\x9f\x98\x80" : "\xe4\xb8\xad");
            check_not_null(next); input = next;
        }
        f.entries[0].text = input;
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f, &config, &source, &error), excess ? CLEARTTY_INVALID_DATA : CLEARTTY_OK);
        if (excess) { check_null(source); check_equal(error.kind, CLEARTTY_CONFIG_ERROR_RANGE); }
        else { const cleartty_profile_config *profile; check_equal(cleartty_config_profile_at(source, 0u, &profile), CLEARTTY_OK); check_equal(profile->title.len, (size_t)count*(supplementary ? 4u : 3u)); }
    }
    }
    for (unsigned file = 0u; file < 2u; ++file) for (unsigned close_original = 0u; close_original < 2u; ++close_original) {
    it("clones committed include snapshots without reader IO and independently owns decoded identity/origin file=%u close_original=%u",file,close_original) {
        f.count = 3u; f.entries[0].text = "include=one.ini\n[surface]\ncols=93\ninclude=one.ini";
        f.entries[1] = (source_entry){"one.ini","/cfg/one.ini","include=font.ini\n[renderer]\nmin_contrast=3",2u,0u};
        f.entries[2] = (source_entry){"font.ini","/cfg/fonts/font.ini",file ? "[font]\nfile=\"../Font Face.ttf\"" : "[font]\nfamily=\"Clone Face\"",3u,1u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"),8,source_read,&f,&config,&source,&error),CLEARTTY_OK); size_t reads = f.reads; f.count = 0u;
        cleartty_config child; check_equal(cleartty_config_source_clone(cleartty_heap_allocator(),source,9,&child,&clone),CLEARTTY_OK); check_equal(f.reads,reads); check_equal(child.generation,9); check_equal(child.surface.cols,93); check_equal(child.renderer.min_contrast,3.f);
        if (file) { check_true(vstr_eq(child.font.file,vstr_from_cstr("../Font Face.ttf"))); check_equal(strcmp(cleartty_config_font_origin(clone),"/cfg/fonts/font.ini"),0); check_not_equal((const void *)child.font.file.data,(const void *)config.font.file.data); }
        else { check_true(vstr_eq(child.font.family,vstr_from_cstr("Clone Face"))); check_null(cleartty_config_font_origin(clone)); check_not_equal((const void *)child.font.family.data,(const void *)config.font.family.data); }
        if (close_original) { cleartty_config_source_destroy(source); source = NULL; check_true(vstr_eq(file ? child.font.file : child.font.family,vstr_from_cstr(file ? "../Font Face.ttf" : "Clone Face"))); }
        else { cleartty_config_source_destroy(clone); clone = NULL; check_true(vstr_eq(file ? config.font.file : config.font.family,vstr_from_cstr(file ? "../Font Face.ttf" : "Clone Face"))); }
    }
    }
    it("rejects invalid clone admission without replacing a committed owner or config value") {
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"),1,source_read,&f,&config,&source,&error),CLEARTTY_OK); cleartty_config output,snapshot; memset(&output,0x5a,sizeof(output)); memcpy(&snapshot,&output,sizeof(output));
        check_equal(cleartty_config_source_clone(cleartty_heap_allocator(),NULL,1,&output,&clone),CLEARTTY_INVALID_ARGUMENT); check_equal(cleartty_config_source_clone(cleartty_heap_allocator(),source,-1,&output,&clone),CLEARTTY_INVALID_ARGUMENT); check_equal(&output,&snapshot,sizeof(output)); check_null(clone);
        check_equal(cleartty_config_source_clone(cleartty_heap_allocator(),source,2,&output,&source),CLEARTTY_INVALID_STATE); check_equal(&output,&snapshot,sizeof(output)); check_true(vstr_eq(config.font.family,vstr_from_cstr("Old")));
    }
    it("admits literal quoted UTF-8 and explicit escaped Windows backslashes") {
        f.entries[0].text = "[font]\nfamily=\"SimSun\"\n";
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 2, source_read, &f, &config, &source, &error), CLEARTTY_OK);
        check_true(vstr_eq(config.font.family, vstr_from_cstr("SimSun"))); check_null(cleartty_config_font_origin(source));
        cleartty_config_source_destroy(source); source = NULL;
        f.entries[0].text = "[font]\nfile=\"C:\\\\Fonts\\\\中文😀.ttf\"";
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 3, source_read, &f, &config, &source, &error), CLEARTTY_OK);
        check_true(vstr_eq(config.font.file, vstr_from_cstr("C:\\Fonts\\\xe4\xb8\xad\xe6\x96\x87\xf0\x9f\x98\x80.ttf")));
        check_true(strcmp(cleartty_config_font_origin(source), "/cfg/root.ini") == 0);
        cleartty_config_source_destroy(source); source = NULL;
        f.entries[0].text = "[font]\nfile=C:\\Fonts\\literal.ttf";
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 4, source_read, &f, &config, &source, &error), CLEARTTY_OK);
        check_true(vstr_eq(config.font.file, vstr_from_cstr("C:\\Fonts\\literal.ttf")));
    }
    it("executes nested includes in order with independent section scope and correct file origin") {
        f.count = 4u;
        f.entries[0].text = "include=\"sub/fonts.ini\"\n[renderer]\nmin_contrast=2\ninclude=colors.ini\natlas_size=2048\n[font]\nsize_pt=16";
        f.entries[1] = (source_entry){"sub/fonts.ini", "/cfg/sub/fonts.ini", "[font]\nfile=\"font.ttf\"\ninclude=base.ini", 2u, 0u};
        f.entries[2] = (source_entry){"base.ini", "/cfg/sub/base.ini", "[font]\nsize_pt=10", 3u, 0u};
        f.entries[3] = (source_entry){"colors.ini", "/cfg/colors.ini", "[renderer]\nmin_contrast=7\n[font]\nligatures=false", 4u, 0u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 8, source_read, &f, &config, &source, &error), CLEARTTY_OK);
        check_equal(config.renderer.min_contrast, 7.0f); check_equal(config.renderer.atlas_size, 2048);
        check_equal(config.font.size_pt, 16.0f); check_false(config.font.ligatures); check_equal(config.generation, 8);
        check_true(strcmp(cleartty_config_font_origin(source), "/cfg/sub/fonts.ini") == 0);
        check_true(vstr_eq(config.font.file, vstr_from_cstr("font.ttf"))); check_equal(f.reads, (size_t)4u);
        check_true(f.bounds_correct);
    }
    it("keeps decoded values after reader input is released and rejects replacing a live source") {
        input = tstr_from_v(vstr_from_cstr("[font]\nfamily=\" A \\\"B\\\" \\\\ C \"")); check_not_null(input);
        f.entries[0].text = input;
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f, &config, &source, &error), CLEARTTY_OK);
        tstr_free(input); input = NULL; f.entries[0].text = NULL;
        check_true(vstr_eq(config.font.family, vstr_from_cstr(" A \"B\" \\ C ")));
        before = config; cleartty_config_source *identity = source;
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 2, source_read, &f, &config, &source, &error), CLEARTTY_INVALID_STATE);
        check_true(source == identity); check_equal(memcmp(&config, &before, sizeof(config)), 0);
    }
    it("rejects malformed escapes surrogates controls and scalar coercion without publication") {
        const char *cases[] = {"[font]\nfamily=\"bad\\q\"", "[font]\nfamily=\"bad", "[font]\nfamily=\"a\"extra",
            "[font]\nfamily=\"\\uD800\"", "[font]\nfamily=\"\\uDC00\"", "[font]\nfamily=\"\\uD800\\u0061\"",
            "[font]\nfamily=\"\\u0000\"", "[font]\nfamily=\"a\\nb\"", "[font]\nfamily=\"\"",
            "[font]\nfamily=\"Con\\u0000solas\"", "[font]\nfamily=\"Con\\u0085solas\"",
            "include=\"bad\\tfile\"", "include=\"\""};
        for (size_t i = 0u; i < sizeof(cases) / sizeof(*cases); ++i) {
            f.entries[0].text = cases[i];
            info("input %s", cases[i]);
            check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f, &config, &source, &error), CLEARTTY_INVALID_DATA);
            check_null(source);
            const cleartty_config_error_kind expected = i == 8u ? CLEARTTY_CONFIG_ERROR_REQUIRED
                : i == 12u ? CLEARTTY_CONFIG_ERROR_INVALID_VALUE : CLEARTTY_CONFIG_ERROR_SYNTAX;
            check_equal(error.kind, expected);
            check_equal(memcmp(&config, &before, sizeof(config)), 0);
            check_true(strcmp(error.path.data, "/cfg/root.ini") == 0);
            cleartty_config_diagnostic_destroy(&error);
        }
    }
    it("clears included file identities when switching to a font family") {
        f.count = 2u;
        f.entries[0].text = "include=child.ini\n[font]\nfile=\"\"\nbold_file=\"\"\nfamily=Consolas\n";
        f.entries[1] = (source_entry){"child.ini", "/cfg/child.ini", "[font]\nfile=regular.ttf\nbold_file=bold.ttf", 2u, 0u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(), cleartty_heap_allocator(), vstr_from_cstr("root.ini"),
            1, source_read, &f, &config, &source, &error), CLEARTTY_OK);
        check_true(vstr_empty(config.font.file));
        check_true(vstr_empty(config.font.bold_file));
        check_true(vstr_eq(config.font.family, vstr_from_cstr("Consolas")));
        check_null(cleartty_config_font_origin(source));
        check_null(cleartty_config_font_style_origin(source, 1u));
    }
    it("owns nested failure locations after all unpublished source files are released") {
        f.count = 2u;
        f.entries[0].text = "include=child.ini\n[font]\nfamily=Old";
        f.entries[1] = (source_entry){"child.ini", "/cfg/child.ini", "[renderer]\natlas_size=12", 2u, 0u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f, &config, &source, &error), CLEARTTY_INVALID_DATA);
        check_null(source); check_equal(memcmp(&config, &before, sizeof(config)), 0);
        check_equal(error.kind, CLEARTTY_CONFIG_ERROR_RANGE); check_equal(error.line, (size_t)2u);
        check_true(strcmp(error.path.data, "/cfg/child.ini") == 0); check_true(strcmp(error.token.data, "12") == 0);
        cleartty_config_diagnostic_destroy(&error); f.count = 1u;
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f, &config, &source, &error), CLEARTTY_IO_ERROR);
        check_equal(error.line, (size_t)1u); check_true(strcmp(error.path.data, "/cfg/root.ini") == 0);
        check_true(strcmp(error.token.data, "child.ini") == 0); check_equal(f.reads, (size_t)4u);
    }
    it("rejects cycles by physical identity even when aliases have different paths") {
        f.count = 2u; f.entries[0].text = "include=alias.ini";
        f.entries[1] = (source_entry){"alias.ini", "/else/alias.ini", "[font]\nfamily=Old", 1u, 0u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f, &config, &source, &error), CLEARTTY_INVALID_DATA);
        check_null(source); check_equal(error.kind, CLEARTTY_CONFIG_ERROR_INCLUDE_CYCLE);
        check_equal(error.line, (size_t)1u); check_equal(f.reads, (size_t)2u);
        check_equal(memcmp(&config, &before, sizeof(config)), 0);
        cleartty_config_diagnostic_destroy(&error); f.entries[1].object_high = 1u; f.reads = 0u;
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 2, source_read, &f, &config, &source, &error), CLEARTTY_OK);
        check_true(vstr_eq(config.font.family, vstr_from_cstr("Old")));
    }
    it("allows repeated completed includes up to the read count bound and rejects one more") {
        input = tstr_from_v(vstr_from_cstr("")); check_not_null(input);
        for (unsigned i = 0u; i < CLEARTTY_CONFIG_MAX_FILES - 1u; ++i) {
            tstr next = tstr_cat(input, "include=child.ini\n"); check_not_null(next); input = next;
        }
        f.count = 2u; f.entries[0].text = input;
        f.entries[1] = (source_entry){"child.ini", "/cfg/child.ini", "[font]\nfamily=Old", 2u, 0u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f, &config, &source, &error), CLEARTTY_OK);
        check_equal(f.reads, (size_t)CLEARTTY_CONFIG_MAX_FILES);
        cleartty_config_source_destroy(source); source = NULL; config = before; f.reads = 0u;
        tstr next = tstr_cat(input, "include=child.ini\n"); check_not_null(next); input = next; f.entries[0].text = input;
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 2, source_read, &f, &config, &source, &error), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(error.kind, CLEARTTY_CONFIG_ERROR_INCLUDE_LIMIT); check_equal(f.reads, (size_t)CLEARTTY_CONFIG_MAX_FILES);
        check_equal(memcmp(&config, &before, sizeof(config)), 0);
    }
    it("bounds active depth independently from total file count") {
        char names[CLEARTTY_CONFIG_MAX_INCLUDE_DEPTH + 1u][32], paths[CLEARTTY_CONFIG_MAX_INCLUDE_DEPTH + 1u][48];
        char texts[CLEARTTY_CONFIG_MAX_INCLUDE_DEPTH + 1u][64];
        f.count = CLEARTTY_CONFIG_MAX_INCLUDE_DEPTH + 1u;
        for (size_t i = 0u; i < f.count; ++i) {
            int n = fmt(names[i], sizeof(names[i]), "f{}.ini", i); check_true(n > 0 && (size_t)n < sizeof(names[i]));
            n = fmt(paths[i], sizeof(paths[i]), "/cfg/f{}.ini", i); check_true(n > 0 && (size_t)n < sizeof(paths[i]));
            n = fmt(texts[i], sizeof(texts[i]), "include=f{}.ini", i + 1u); check_true(n > 0 && (size_t)n < sizeof(texts[i]));
            f.entries[i] = (source_entry){names[i], paths[i], texts[i], i + 1u, 0u};
        }
        f.entries[CLEARTTY_CONFIG_MAX_INCLUDE_DEPTH - 1u].text = "[font]\nfamily=Old";
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("f0.ini"), 1, source_read, &f, &config, &source, &error), CLEARTTY_OK);
        check_equal(f.reads, (size_t)CLEARTTY_CONFIG_MAX_INCLUDE_DEPTH);
        cleartty_config_source_destroy(source); source = NULL; config = before; f.reads = 0u;
        f.entries[CLEARTTY_CONFIG_MAX_INCLUDE_DEPTH - 1u].text = texts[CLEARTTY_CONFIG_MAX_INCLUDE_DEPTH - 1u];
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("f0.ini"), 2, source_read, &f, &config, &source, &error), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(error.kind, CLEARTTY_CONFIG_ERROR_INCLUDE_LIMIT); check_equal(f.reads, (size_t)CLEARTTY_CONFIG_MAX_INCLUDE_DEPTH);
        check_null(source); check_equal(memcmp(&config, &before, sizeof(config)), 0);
    }
    it("admits exact aggregate source capacity and rejects excess before publishing") {
        const char prefix[] = "[font]\nfamily=Old\n#";
        input = tstr_new_len(NULL, CLEARTTY_CONFIG_MAX_SOURCE_BYTES); check_not_null(input);
        memset(input, '#', tstr_len(input)); memcpy(input, prefix, sizeof(prefix) - 1u);
        for (size_t i = 1023u; i < tstr_len(input); i += 1024u) input[i] = '\n';
        f.entries[0].text = input;
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f, &config, &source, &error), CLEARTTY_OK);
        cleartty_config_source_destroy(source); source = NULL; config = before; f.reads = 0u;
        f.count = 2u; f.entries[0].text = "include=large.ini";
        f.entries[1] = (source_entry){"large.ini", "/cfg/large.ini", input, 2u, 0u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 2, source_read, &f, &config, &source, &error), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(error.kind, CLEARTTY_CONFIG_ERROR_INCLUDE_LIMIT); check_null(source);
        check_equal(memcmp(&config, &before, sizeof(config)), 0);
    }
    it("bounds quoted INI values without truncating the configured text") {
        const char prefix[] = "[font]\nfile=\"";
        size_t prefix_length = sizeof(prefix)-1u;
        size_t length = prefix_length + CLEARTTY_CONFIG_MAX_FONT_SOURCE_BYTES + 1u;
        input = tstr_new_len(NULL, length); check_not_null(input);
        memcpy(input, prefix, prefix_length);
        memset(input+prefix_length, 'A', CLEARTTY_CONFIG_MAX_FONT_SOURCE_BYTES);
        input[length-1u] = '"'; f.entries[0].text = input;
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f, &config, &source, &error), CLEARTTY_OK);
        check_equal(config.font.file.len, (size_t)CLEARTTY_CONFIG_MAX_FONT_SOURCE_BYTES);
        check_equal(config.font.file.data[0], 'A'); check_equal(config.font.file.data[CLEARTTY_CONFIG_MAX_FONT_SOURCE_BYTES-1u], 'A');
        cleartty_config_source_destroy(source); source = NULL; config = before; f.reads = 0u;
        check_true(tstr_set_len_checked(input, length-1u) != 0);
        tstr next = tstr_cat(input, "A\""); check_not_null(next); input = next; f.entries[0].text = input;
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 2, source_read, &f, &config, &source, &error), CLEARTTY_INVALID_DATA);
        check_equal(error.kind, CLEARTTY_CONFIG_ERROR_RANGE); check_null(source);
        check_equal(memcmp(&config, &before, sizeof(config)), 0);
    }
    it("rejects malformed source encoding including ignored comments and bad arguments") {
        f.entries[0].text = "[font]\nfamily=Old\n#\xff";
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, source_read, &f, &config, &source, &error), CLEARTTY_INVALID_DATA);
        check_null(source); check_equal(error.status, CLEARTTY_INVALID_DATA);
        check_equal(memcmp(&config, &before, sizeof(config)), 0);
        cleartty_config_diagnostic_destroy(&error);
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr(""), 1, source_read, &f, &config, &source, &error), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), -1, source_read, &f, &config, &source, &error), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 1, NULL, &f, &config, &source, &error), CLEARTTY_INVALID_ARGUMENT);
        check_null(error.path.data); check_equal(error.status, CLEARTTY_OK); check_null(source);
    }
}
