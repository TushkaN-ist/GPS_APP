#include "lang.h"
#include "settings.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#define chdir _chdir
#define make_dir(dir) _mkdir(dir)
#else
#include <sys/stat.h>
#include <unistd.h>
#define make_dir(dir) mkdir(dir,0700)
#endif

static void write_file(const char *path,const char *content)
{
    FILE *f=fopen(path,"wb");
    assert(f && fputs(content,f)>=0 && !fclose(f));
}

static int probe(const char *path)
{
    return strcmp(path,"voice_bad.bin")!=0;
}

int main(void)
{
    make_dir("build/tests/lang-fixture");
    assert(!chdir("build/tests/lang-fixture"));
    make_dir("languages");
    write_file("languages/xx.ini","\xef\xbb\xbf# test\r\nNAME=Français\r\nSAVE=Enregistrer\r\n"
               "DISTANCE_KM=%d,%02d km\nDISTANCE_M=%s m\nSETTINGS=%n\nSEARCH=Rechercher\n"
               "GPS_STATUS=GPS\nRETURN_IN=%10000d\nLANGUAGE=\xff\nCITY_TLT=Togliatti\n");
    write_file("languages/en.ini","NAME=Example\nSAVE=Changed\n");
    write_file("languages/ignored.ini","SETTINGS=Example\n");
    write_file("voice_ru.bin","test");
    write_file("voice_en.bin","test");
    write_file("voice_alice.bin","test");
    write_file("voice_bad.bin","test");
    packs_scan(probe);
    assert(!strcmp(lang_code(),"ru") && !strcmp(tr(SETTINGS),"Настройки"));
    assert(!strcmp(tr(BUSES),"Автобусы") && !strcmp(tr(TRAMS),"Трамваи") &&
           !strcmp(tr(TROLLEYS),"Троллейбусы") && !strcmp(tr(TRANSIT_STOP),"Остановка"));
    assert(!strcmp(lang_houses(21),"дом") && !strcmp(lang_houses(22),"дома"));
    assert(!strcmp(lang_houses(111),"домов"));
    assert(!strcmp(pack_name("xx"),"Français"));
    assert(!pack_path("bad") && !pack_path("auto"));
    assert(!strcmp(pack_voice("en","auto"),"en"));
    assert(!strcmp(pack_voice("en","ru"),"ru"));
    assert(!strcmp(pack_voice("xx","auto"),"ru"));
    assert(!strcmp(pack_voice("en","missing"),"en"));
    assert(!strcmp(pack_path("alice"),"voice_alice.bin"));
    Settings s=settings_defaults();
    settings_adjust(&s,SET_PACK,1);
    assert(!strcmp(s.voice,"alice"));
    settings_adjust(&s,SET_PACK,-1);
    assert(!strcmp(s.voice,"auto"));
    settings_adjust(&s,SET_LANGUAGE,1);
    lang_set(s.language);
    assert(!strcmp(tr(SAVE),"Save") && !strcmp(tr(LEFT),"Turn left"));
    assert(!strcmp(tr(BUS),"Bus") && !strcmp(tr(TRAM),"Tram") &&
           !strcmp(tr(TROLLEY),"Trolleybus") && !strcmp(tr(TRANSIT_STOP),"Stop"));
    assert(!strcmp(lang_map("Тольятти"),"Tolyatti"));
    assert(!strcmp(lang_map("Santa Cruz"),"Santa Cruz"));
    assert(!strcmp(lang_houses(21),"addresses"));
    settings_adjust(&s,SET_LANGUAGE,1);
    lang_set(s.language);
    assert(!strcmp(lang_code(),"xx") && !strcmp(tr(SAVE),"Enregistrer"));
    assert(!strcmp(tr(TROLLEYS),"Trolleybuses"));
    assert(!strcmp(tr(SEARCH),"Rechercher") && !strcmp(lang_map("Тольятти"),"Togliatti"));
    assert(!strcmp(tr(DISTANCE_KM),"%d,%02d km"));
    assert(!strcmp(tr(DISTANCE_M),"%d m") && !strcmp(tr(SETTINGS),"Settings"));
    assert(!strcmp(tr(LANGUAGE),"Language") && !strcmp(tr(RETURN_IN),"Recentering in %d s"));
    for (int i=1;i<TXT_COUNT;++i) assert(*lang_text((Message)i));
    settings_adjust(&s,SET_LANGUAGE,1);
    assert(!strcmp(s.language,"ru"));
    lang_set(s.language);
    assert(!strcmp(tr(SAVE),"Сохранить"));
    lang_set("missing");
    assert(!strcmp(lang_code(),"ru"));
    assert(!remove("languages/xx.ini"));
    lang_set("xx");
    assert(!strcmp(tr(SAVE),"Save"));
    puts("Language catalog and installed voice selection tests passed.");
    return 0;
}
