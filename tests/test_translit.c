#include "translit.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void check(const char *source,const char *lang,const char *expected)
{
    char out[256];
    translit_name(out,sizeof(out),source,lang);
    if (strcmp(out,expected))
        fprintf(stderr,"%s: %s -> %s (expected %s)\n",lang,source,out,expected);
    assert(!strcmp(out,expected));

    /* The truncation boundary must be valid in either script, even when
       the input contains multi-byte punctuation or the output expands. */
    size_t len=strlen(expected);
    for (size_t cap=1;cap<=len+1;++cap) {
        memset(out,0x55,sizeof(out));
        translit_name(out,cap,source,lang);
        assert(out[cap]==0x55 && memchr(out,0,cap));
        size_t used=strlen(out);
        assert(used<cap && used<=len && !memcmp(out,expected,used));
        assert((expected[used]&0xc0)!=0x80);
        if (cap>len) assert(used==len);
    }
}

int main(void)
{
    assert(!translit_latin(NULL) && !translit_latin("") && !translit_latin("RU"));
    assert(!translit_latin("ru-RU") && !translit_latin("UK_ua") && !translit_latin("be"));
    assert(!translit_latin("SR") && !translit_latin("sah") && !translit_latin("az-Cyrl"));
    assert(translit_latin("EN") && translit_latin("en-US") && translit_latin("sr_Latn_RS"));
    assert(translit_latin("fr") && translit_latin("de") && translit_latin("pl"));

    check("улица Фрунзе","en","ulitsa Frunze");
    check("Революционная улица","EN","Revolyutsionnaya ulitsa");
    check("улица Жукова","de","ulitsa Zhukova");
    check("пр-т Ленина","es","pr-t Lenina");
    check("Тольятти","en","Tolyatti");
    check("Сызрань","en","Syzran");
    check("Щёлково","en","Shchyolkovo");
    check("ШОССЕ М-5","en","SHOSSE M-5");
    check("ул. 40 лет ВЛКСМ","en","ul. 40 let VLKSM");
    check("проезд № 3, 5-й подъезд","en","proezd № 3, 5-y podezd");
    check("улица III Интернационала","en","ulitsa III Internatsionala");
    check("вуліца Янкі Купалы","en","vulitsa Yanki Kupaly");
    check("вулиця Лесі Українки","en","vulytsia Lesi Ukrainky");
    check("Київ","en","Kyiv");

    check("улица 8 Марта, 15A","ru","улица 8 Марта, 15A");
    check("улица III Интернационала","RU","улица III Интернационала");
    check("Accès Villa Yéyé","en","Accès Villa Yéyé");
    check("Main Street","ru","Мейн Стрит");
    check("Shchukina","ru","Щукина");
    check("M5 / Rue de la Costa","ru","M5 / Рю де ла Коста");
    check("Accès Villa Yéyé","ru","Аксес Вилла Йейе");
    check("Müllerstraße","ru","Мюллерстрассе");
    check("King George VI","ru","Кинг Георге VI");
    check("Park Road","ru","Парк Роуд");
    check("Škoda","ru","Шкода");
    check("Monaco","ru","Монако");
    check("42 | Ⅲ → 55","en","42 | Ⅲ → 55");
    check("𐍈","ru","𐍈");
    check("\xd0","en","?");
    check("X\xf4\x90\x80\x80","en","X?");
    check("","en","");
    char none='X';
    translit_name(&none,0,"hi","en");
    assert(none=='X');
    translit_name(&none,1,NULL,"en");
    assert(!none);
    puts("Street transliteration tests passed.");
    return 0;
}
