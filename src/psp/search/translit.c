#include "translit.h"
#include <string.h>
#include <strings.h>

static unsigned lower(unsigned c)
{
    return c>='A' && c<='Z' ? c+32 : c;
}

int translit_latin(const char *language)
{
    if (!language || !*language) return 0;
    /* Fast path for the two built-in choices. */
    if (language[1] && !language[2]) {
        unsigned a=lower((unsigned char)language[0]),b=lower((unsigned char)language[1]);
        if (a=='e' && b=='n') return 1;
        if (a=='r' && b=='u') return 0;
    }
    const char *tag=language+strcspn(language,"-_");
    for (const char *p=tag;*p;) {
        ++p;
        size_t len=strcspn(p,"-_");
        if (len==4 && !strncasecmp(p,"Latn",4)) return 1;
        if (len==4 && !strncasecmp(p,"Cyrl",4)) return 0;
        p+=len;
    }
    static const char cyrl[][4]={
        "ru","uk","be","bg","mk","sr","kk","ky","tg","mn","tt","ba","cv",
        "ab","av","ce","os","sah","mhr","myv","udm","mdf","bxr","tyv"
    };
    size_t n=(size_t)(tag-language);
    if (n==2 || n==3) {
        for (size_t i=0;i<sizeof(cyrl)/sizeof(*cyrl);++i)
            if (!cyrl[i][n] && !strncasecmp(cyrl[i],language,n)) return 0;
    }
    return 1;
}

/* Return a single scalar value. Invalid bytes cannot swallow a following
   terminator or split a valid multi-byte character at the output limit. */
static unsigned read_char(const unsigned char **p)
{
    unsigned c=*(*p)++;
    if (c<128) return c;
    if (c<194 || c>244) return '?';
    unsigned n=c<224 ? 1 : c<240 ? 2 : 3;
    c&=63>>n;
    for (unsigned i=0;i<n;++i) {
        if ((**p&192)!=128) return '?';
        c=(c<<6)|(*(*p)++ & 63);
    }
    if ((n==2 && c<2048) || (n==3 && c<65536) || c>0x10ffff ||
        (c>=0xd800 && c<=0xdfff)) return '?';
    return c;
}

static int upper_cyr(unsigned c)
{
    return (c>=0x400 && c<=0x42f) || (c>=0x490 && c<=0x4ff && !(c&1));
}

static const char *latin(unsigned c,int first,int ukrainian)
{
    static const char letters[32][5]={
        "a","b","v","g","d","e","zh","z","i","y","k","l","m","n","o","p",
        "r","s","t","u","f","kh","ts","ch","sh","shch","","y","","e","yu","ya"
    };
    if (c>=U'А' && c<=U'я') {
        if (c<=U'Я') c+=32;
        if (ukrainian) {
            if (c==U'г') return "h";
            if (c==U'и') return "y";
            if (c==U'й') return first ? "y" : "i";
            if (c==U'ю') return first ? "yu" : "iu";
            if (c==U'я') return first ? "ya" : "ia";
        }
        return letters[c-U'а'];
    }
    if (c>=0x400 && c<=0x40f) c+=80;
    if (c>=0x490 && c<=0x4ff) c|=1;
    switch (c) {
    case U'ё': return "yo";
    case U'і': return "i";
    case U'ї': return first ? "yi" : "i";
    case U'є': return first ? "ye" : "ie";
    case U'ґ': return "g";
    case U'ў': case U'ұ': case U'ү': return "u";
    case U'ә': return "a";
    case U'ө': return "o";
    case U'қ': return "q";
    case U'ғ': return "gh";
    case U'ң': return "ng";
    case U'һ': return "h";
    case U'җ': case U'ј': return "j";
    case U'љ': return "lj";
    case U'њ': return "nj";
    case U'ћ': return "ch";
    case U'ђ': return "dj";
    case U'џ': return "dzh";
    case U'ѓ': return "gj";
    case U'ќ': return "kj";
    default: return NULL;
    }
}

/* Only choose Ukrainian-specific mappings when the source provides a clue. */
static int ukrainian_name(const unsigned char *p)
{
    while (*p) {
        if (p[0]==0xd0) {
            if (p[1]==0x84 || p[1]==0x87) return 1; /* Є, Ї */
            if ((p[1]==0xb2 || p[1]==0x92) &&
                !strncmp((const char *)p+2,"улиця",sizeof("улиця")-1))
                return 1;
        }
        if (p[0]==0xd1 && (p[1]==0x94 || p[1]==0x97)) return 1;
        if (p[0]==0xd2 && (p[1]==0x90 || p[1]==0x91)) return 1;
        ++p;
    }
    return 0;
}

/* Most names require no reverse conversion. Leave mixed Cyrillic names
   alone as well, including initials, Latin road IDs and house suffixes. */
static int already_cyr(const unsigned char *p)
{
    while (*p) {
        if (*p>=0xd0 && *p<=0xd3) return 1;
        ++p;
    }
    return 0;
}

static unsigned plain(unsigned c)
{
    static const char base[]=
        "aaaaaa.ceeeeiiiidnooooo.ouuuuy.."
        "aaaaaa.ceeeeiiiidnooooo.ouuuuy.y"
        "aaaaaaccccccccddddeeeeeeeeeegggg"
        "gggghhhhiiiiiiiiii..jjkkklllllll"
        "lllnnnnnnnnnoooooo..rrrrrrssssss"
        "ssttttttuuuuuuuuuuuuwwyyyzzzzzzs";
    if (c>=192 && c<=383) return base[c-192];
    return lower(c);
}

static int upper_latin(unsigned c)
{
    if (c<128) return c>='A' && c<='Z';
    if (c<256) return c>=192 && c<=222;
    if (c==U'İ' || c==U'Ÿ' || c==U'ẞ') return 1;
    return (c<313 || (c>=330 && c<377)) ? !(c&1) : (c&1);
}

/* This is spelling-based transliteration. A local name:ru always takes
   precedence over these approximations of foreign pronunciation. */
static unsigned cyrillic(unsigned c,const unsigned char **next,unsigned *tail)
{
    static const unsigned short letters[]={
        U'а',U'б',U'к',U'д',U'е',U'ф',U'г',U'х',U'и',U'д',
        U'к',U'л',U'м',U'н',U'о',U'п',U'к',U'р',U'с',U'т',U'у',U'в',U'в',U'к',U'и',U'з'
    };
    switch (c) {
    case U'Æ': case U'æ': case U'Ä': case U'ä': return U'э';
    case U'Œ': case U'œ': case U'Ö': case U'ö': return U'ё';
    case U'Ü': case U'ü': return U'ю';
    case U'ß': case U'ẞ': *tail=U'с'; return U'с';
    case U'Ñ': case U'ñ': *tail=U'ь'; return U'н';
    case U'Č': case U'č': return U'ч';
    case U'Ç': case U'ç': case U'Ś': case U'ś': return U'с';
    case U'Ş': case U'ş': case U'Š': case U'š': return U'ш';
    case U'Ž': case U'ž': case U'Ż': case U'ż': return U'ж';
    case U'Þ': case U'þ': return U'т';
    case U'Ĳ': case U'ĳ': return U'й';
    }
    unsigned a=plain(c);
    if (a<'a' || a>'z') return 0;
    const unsigned char *p=*next;
    unsigned b=lower(*p);
    if (a=='s' && b=='h' && lower(p[1])=='c' && lower(p[2])=='h') {
        *next=p+3;
        return U'щ';
    }
    if (a=='s' && b=='c' && lower(p[1])=='h') {
        *next=p+2;
        return U'ш';
    }
    if (b>='a' && b<='z') {
        unsigned letter=0;
        switch ((a<<8)|b) {
#define PAIR(x,y) (((x)<<8)|(y))
        case PAIR('z','h'): letter=U'ж'; break;
        case PAIR('k','h'): letter=U'х'; break;
        case PAIR('s','h'): letter=U'ш'; break;
        case PAIR('c','h'): letter=U'ч'; break;
        case PAIR('t','s'): letter=U'ц'; break;
        case PAIR('t','h'): letter=U'т'; break;
        case PAIR('p','h'): letter=U'ф'; break;
        case PAIR('c','k'): letter=U'к'; break;
        case PAIR('y','o'): letter=U'ё'; break;
        case PAIR('y','u'): letter=U'ю'; break;
        case PAIR('y','a'): letter=U'я'; break;
        case PAIR('y','e'): letter=U'е'; break;
        case PAIR('e','e'): letter=U'и'; break;
        case PAIR('o','u'): case PAIR('o','o'): letter=U'у'; break;
        case PAIR('a','i'): case PAIR('a','y'): letter=U'е'; *tail=U'й'; break;
        case PAIR('o','a'): letter=U'о'; *tail=U'у'; break;
        case PAIR('q','u'): letter=U'к'; *tail=U'в'; break;
        case PAIR('u','e'): letter=U'ю'; break;
#undef PAIR
        }
        if (letter) { *next=p+1; return letter; }
    }
    if (a=='c' || a=='y') {
        if (b>=192) b=plain(read_char(&p));
        if (a=='c' && (b=='e' || b=='i' || b=='y')) return U'с';
        if (a=='y' && (b=='e' || b=='i' || b=='a' || b=='o' || b=='u')) return U'й';
    }
    if (a=='x' || a=='j') *tail=a=='x' ? U'с' : U'ж';
    return letters[a-'a'];
}

static int roman(const unsigned char *p)
{
    int len=0;
    while (*p && strchr("IVXLCDM",*p)) { ++p; ++len; }
    if (!len) return 0;
    unsigned c=*p ? read_char(&p) : 0;
    if ((lower(c)>='a' && lower(c)<='z') || (c>=192 && c<=383)) return 0;
    return len;
}

void translit_name(char *out,size_t cap,const char *original,const char *language)
{
    if (!out || !cap) return;
    if (!original) { *out=0; return; }
    const unsigned char *p=(const unsigned char *)original;
    int use_latin=translit_latin(language);
    int reverse=!use_latin && !already_cyr(p);
    int ukrainian=use_latin && ukrainian_name(p);
    int previous_upper=0,first=1;
    while (*p && cap>1) {
        const unsigned char *start=p;
        unsigned c=read_char(&p);
        if (use_latin && c>=0x400 && c<0x500) {
            const char *piece=latin(c,first,ukrainian);
            if (piece) {
                int upper=upper_cyr(c);
                const unsigned char *next=p;
                int caps=upper && (previous_upper || (*p && upper_cyr(read_char(&next))));
                size_t len=strlen(piece);
                if (cap<=len) break;
                for (size_t i=0;i<len;++i)
                    *out++=upper && (caps || !i) ? piece[i]-32 : piece[i];
                cap-=len;
                first=0;
                previous_upper=upper;
                continue;
            }
        }
        if (reverse) {
            if (c>=0x300 && c<=0x36f) continue;
            if (first && c>='A' && c<='Z') {
                int len=roman(start);
                if (!len && (*p=='-' || *p==' ')) {
                    if (p[1]>='0' && p[1]<='9') len=1;
                }
                if (!len && *p>='0' && *p<='9') len=1;
                if (len) {
                    if (cap<=(size_t)len) break;
                    memcpy(out,start,len);
                    out+=len;
                    cap-=len;
                    p=start+len;
                    continue;
                }
            }
            unsigned tail=0,letter=cyrillic(c,&p,&tail);
            if (letter) {
                if (cap<=(tail ? 4u : 2u)) break;
                int upper=upper_latin(c);
                int caps=upper && (previous_upper || (*p>='A' && *p<='Z'));
                if (upper) letter=letter==U'ё' ? U'Ё' : letter-32;
                *out++=(char)(192|(letter>>6));
                *out++=(char)(128|(letter&63));
                if (tail) {
                    if (caps) tail-=32;
                    *out++=(char)(192|(tail>>6));
                    *out++=(char)(128|(tail&63));
                }
                cap-=tail ? 4 : 2;
                first=0;
                previous_upper=upper;
                continue;
            }
        }
        first=1;
        previous_upper=0;
        if (c=='?') {
            *out++='?';
            --cap;
            continue;
        }
        size_t n=(size_t)(p-start);
        if (cap<=n) break;
        memcpy(out,start,n);
        out+=n;
        cap-=n;
    }
    *out=0;
}
