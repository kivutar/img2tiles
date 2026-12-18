#include <u.h>
#include <libc.h>
#include <draw.h>
#include <memdraw.h>

enum {
	Ncol = 16,
	Maxtile = 2048,
};

typedef struct Mach Mach;

/* the tiles of a console: colours, palette file, tile and map formats */
struct Mach {
	char	*name;
	int	bits;
	int	size;
	void	(*get)(uchar*, uchar*);
	void	(*put)(uchar*, uchar*);
	void	(*tile)(uchar*, uchar*);
	void	(*entry)(uchar*, int, int, int);
	int	maxtile;
	int	bycolumn;	/* tile order in a sprite */
};

static void
smsget(uchar *e, uchar *l)
{
	l[0] = e[0] & 3;
	l[1] = e[0]>>2 & 3;
	l[2] = e[0]>>4 & 3;
}

static void
smsput(uchar *e, uchar *l)
{
	e[0] = l[0] | l[1]<<2 | l[2]<<4;
}

/* each row is 4 bitplanes */
static void
smstile(uchar *b, uchar *p)
{
	int x, y, i;

	for(y = 0; y < 8; y++)
		for(i = 0; i < 4; i++){
			*b = 0;
			for(x = 0; x < 8; x++)
				*b |= (p[y*8 + x]>>i & 1) << 7-x;
			b++;
		}
}

static void
smsentry(uchar *e, int t, int h, int v)
{
	t |= h<<9 | v<<10;
	e[0] = t;
	e[1] = t>>8;
}

static void
mdget(uchar *e, uchar *l)
{
	l[0] = e[1]>>1 & 7;
	l[1] = e[1]>>5;
	l[2] = e[0]>>1 & 7;
}

static void
mdput(uchar *e, uchar *l)
{
	e[0] = l[2]<<1;
	e[1] = l[0]<<1 | l[1]<<5;
}

/* two pixels a byte */
static void
mdtile(uchar *b, uchar *p)
{
	int i;

	for(i = 0; i < 32; i++)
		b[i] = p[2*i]<<4 | p[2*i + 1];
}

static void
mdentry(uchar *e, int t, int h, int v)
{
	t |= h<<11 | v<<12;
	e[0] = t>>8;
	e[1] = t;
}

Mach machs[] = {
	"sms",	2, 1, smsget, smsput, smstile, smsentry, 512, 0,
	"md",	3, 2, mdget, mdput, mdtile, mdentry, 2048, 1,
};

Mach *mach;
int max;
uchar pal[Ncol][3];
int npal;
int wid, ht;
uchar *pix;
uchar tile[Maxtile][64];
int ntile;

void*
emalloc(ulong n)
{
	void *p;

	if((p = mallocz(n, 1)) == nil)
		sysfatal("malloc: %r");
	return p;
}

int
slot(uchar *l, int add)
{
	int i;

	for(i = 0; i < npal; i++)
		if(memcmp(pal[i], l, 3) == 0)
			return i;
	if(!add || npal == Ncol)
		return -1;
	memmove(pal[npal], l, 3);
	return npal++;
}

void
readpal(char *name)
{
	uchar e[Ncol*2];
	int fd, n;

	if((fd = open(name, OREAD)) < 0)
		sysfatal("%s: %r", name);
	n = readn(fd, e, sizeof e);
	close(fd);
	for(npal = 0; npal < Ncol && npal < n/mach->size; npal++)
		mach->get(e + npal*mach->size, pal[npal]);
}

void
writepal(char *name)
{
	uchar e[Ncol*2];
	int fd, i;

	memset(e, 0, sizeof e);
	for(i = 0; i < npal; i++)
		mach->put(e + i*mach->size, pal[i]);
	if((fd = create(name, OWRITE, 0666)) < 0 || write(fd, e, Ncol*mach->size) != Ncol*mach->size)
		sysfatal("%s: %r", name);
	close(fd);
}

void
readpix(char *name, int add)
{
	Memimage *i, *t;
	uchar *buf, *b, l[3];
	int fd, n, k, c;

	if((fd = open(name, OREAD)) < 0)
		sysfatal("%s: %r", name);
	if((i = readmemimage(fd)) == nil)
		sysfatal("%s: %r", name);
	close(fd);
	wid = Dx(i->r);
	ht = Dy(i->r);
	if(wid%8 || ht%8)
		sysfatal("%s: %dx%d is not made of 8x8 tiles", name, wid, ht);
	if((t = allocmemimage(i->r, RGB24)) == nil)
		sysfatal("allocmemimage: %r");
	memimagedraw(t, t->r, i, i->r.min, nil, ZP, S);
	n = wid*ht*3;
	buf = emalloc(n);
	unloadmemimage(t, t->r, buf, n);
	pix = emalloc(wid*ht);
	for(k = 0, b = buf; k < wid*ht; k++, b += 3){
		l[0] = (b[2]*max + 127) / 255;
		l[1] = (b[1]*max + 127) / 255;
		l[2] = (b[0]*max + 127) / 255;
		if((c = slot(l, add)) < 0)
			sysfatal("%s: pixel %d,%d: colour not in the palette", name, k%wid, k/wid);
		pix[k] = c;
	}
	free(buf);
	freememimage(t);
	freememimage(i);
}

void
gettile(uchar *p, int x, int y)
{
	int i;

	for(i = 0; i < 8; i++)
		memmove(p + i*8, pix + (y+i)*wid + x, 8);
}

void
flip(uchar *d, uchar *s, int h, int v)
{
	int x, y;

	for(y = 0; y < 8; y++)
		for(x = 0; x < 8; x++)
			d[y*8 + x] = s[(v ? 7-y : y)*8 + (h ? 7-x : x)];
}

/* the tile number, with how to flip it, for a tile of the map */
int
findtile(uchar *p, int *h, int *v)
{
	uchar f[64];
	int i, k;

	for(k = 0; k < 4; k++){
		flip(f, p, k&1, k>>1);
		for(i = 0; i < ntile; i++)
			if(memcmp(tile[i], f, 64) == 0){
				*h = k&1;
				*v = k>>1;
				return i;
			}
	}
	if(ntile == mach->maxtile)
		sysfatal("more than %d tiles", mach->maxtile);
	memmove(tile[ntile], p, 64);
	*h = *v = 0;
	return ntile++;
}

void
addtile(uchar *p)
{
	if(ntile == Maxtile)
		sysfatal("more than %d tiles", Maxtile);
	memmove(tile[ntile++], p, 64);
}

void
sprites(int fw, int fh)
{
	uchar p[64];
	int fx, fy, a, b;

	if(wid%fw || ht%fh)
		sysfatal("%dx%d is not made of %dx%d frames", wid, ht, fw, fh);
	for(fy = 0; fy < ht; fy += fh)
		for(fx = 0; fx < wid; fx += fw)
			for(a = 0; a < (mach->bycolumn ? fw : fh); a += 8)
				for(b = 0; b < (mach->bycolumn ? fh : fw); b += 8){
					if(mach->bycolumn)
						gettile(p, fx+a, fy+b);
					else
						gettile(p, fx+b, fy+a);
					addtile(p);
				}
}

void
map(char *name, int bycolumn)
{
	uchar p[64], *e, *m;
	int fd, n, x, y, i, t, h, v;

	n = wid/8 * ht/8 * 2;
	m = emalloc(n);
	for(y = 0; y < ht/8; y++)
		for(x = 0; x < wid/8; x++){
			gettile(p, x*8, y*8);
			t = findtile(p, &h, &v);
			i = bycolumn ? x*(ht/8) + y : y*(wid/8) + x;
			e = m + 2*i;
			mach->entry(e, t, h, v);
		}
	if((fd = create(name, OWRITE, 0666)) < 0 || write(fd, m, n) != n)
		sysfatal("%s: %r", name);
	close(fd);
	free(m);
}

void
usage(void)
{
	fprint(2, "usage: %s [-m sms|md] [-p palette | -P palette] [-f wxh | -n map [-c]] image\n", argv0);
	exits("usage");
}

void
main(int argc, char *argv[])
{
	char *m, *f, *s, *rpal, *wpal, *mapname;
	uchar b[32];
	int i, fw, fh, bycolumn;

	m = "sms";
	f = "8x8";
	rpal = wpal = mapname = nil;
	bycolumn = 0;
	ARGBEGIN{
	case 'm':
		m = EARGF(usage());
		break;
	case 'p':
		rpal = EARGF(usage());
		break;
	case 'P':
		wpal = EARGF(usage());
		break;
	case 'f':
		f = EARGF(usage());
		break;
	case 'n':
		mapname = EARGF(usage());
		break;
	case 'c':
		bycolumn = 1;
		break;
	default:
		usage();
	}ARGEND
	if(argc != 1 || rpal != nil && wpal != nil)
		usage();
	for(mach = machs; mach < machs + nelem(machs); mach++)
		if(strcmp(mach->name, m) == 0)
			break;
	if(mach == machs + nelem(machs))
		usage();
	max = (1<<mach->bits) - 1;
	fw = strtol(f, &s, 10);
	if(*s++ != 'x' || fw <= 0 || fw%8)
		usage();
	fh = strtol(s, nil, 10);
	if(fh <= 0 || fh%8)
		usage();

	memimageinit();
	if(rpal != nil)
		readpal(rpal);
	readpix(argv[0], rpal == nil);
	if(wpal != nil)
		writepal(wpal);
	if(mapname != nil)
		map(mapname, bycolumn);
	else
		sprites(fw, fh);
	for(i = 0; i < ntile; i++){
		mach->tile(b, tile[i]);
		if(write(1, b, 32) != 32)
			sysfatal("write: %r");
	}
	exits(nil);
}
