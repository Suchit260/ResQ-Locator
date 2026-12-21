/*
 * ============================================================================
 *  ResQ-Locator : Nearest Emergency Services Finder
 *  Course   : Data Structures and Applications  (Experiential Learning)
 *  Core DS  : 2-D KD-Tree  (axis 0 = longitude -> x,  axis 1 = latitude -> y)
 *
 *  What it does
 *    - Stores hospitals, police stations, fire stations and pharmacies of a city
 *    - "Find nearest hospital to my location"        -> Nearest / K-Nearest search
 *    - "Find all services within 5 km"                -> Range search
 *    - Add a new service                              -> KD-tree insertion
 *    - Shows an ASCII map, the KD-tree itself, and a speed test vs brute force
 *
 *  Compile :  gcc resq_locator.c -o resq_locator -lm
 *  Run     :  ./resq_locator          (Windows: resq_locator.exe)
 *  Data    :  services.csv  (type,name,lat,lon)  - created when you add a service
 *
 *  NOTE: the built-in coordinates are approximate sample data for a demo.
 *        In a real emergency dial 112.
 * ============================================================================
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <ctype.h>
#include <errno.h>

#ifdef _WIN32
#include <windows.h>
#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#endif
static void enable_ansi(void)               /* lets Windows 10+ show colours */
{
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (GetConsoleMode(h, &mode))
        SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
}
#else
static void enable_ansi(void) {}
#endif

/* ------------------------------ constants -------------------------------- */
#define PI              3.14159265358979323846
#define LAT0            12.97          /* city centre (Bengaluru)             */
#define LON0            77.59
#define KM_PER_DEG_LAT  110.57
#define DATAFILE        "services.csv"
#define UI_W            64             /* inner width of every box            */
#define MAP_W           64
#define MAP_H           18
#define MAXK            5

#define RESET   "\033[0m"
#define BOLD    "\033[1m"
#define DIM     "\033[2m"
#define REV     "\033[7m"
#define RED     "\033[31m"
#define GREEN   "\033[32m"
#define YELLOW  "\033[33m"
#define BLUE    "\033[94m"
#define MAGENTA "\033[95m"
#define CYAN    "\033[36m"

/* ------------------------------ data types ------------------------------- */
typedef enum { HOSPITAL, POLICE, FIRE, PHARMACY, NTYPES } Type;
static const char *TYPE_NAME[NTYPES] = { "Hospital", "Police", "Fire", "Pharmacy" };
static const char  TYPE_SYM[NTYPES]  = { 'H', 'P', 'F', 'R' };
static const char *TYPE_COL[NTYPES]  = { RED, BLUE, YELLOW, GREEN };

typedef struct {
    char   name[48];
    Type   type;
    double lat, lon;      /* what the user sees                               */
    double x, y;          /* flat km coordinates used by the KD-tree          */
} Service;

typedef struct KDNode {
    Service svc;
    struct KDNode *left, *right;
} KDNode;

typedef struct { const KDNode *node; double d2; } Hit;   /* d2 = distance^2  */

/* ------------------------------- globals --------------------------------- */
static KDNode *root = NULL;
static int     n_services = 0;
static double  km_per_deg_lon;

static double  my_lat, my_lon, my_x, my_y;      /* user location              */
static char    my_place[40];

static int     visited;                         /* nodes touched by a search  */
static int     type_filter = -1;                /* -1 = any type              */
static Hit     hits[MAXK];
static int     nhits, cur_k;
static int     last_insert_depth;
static int     sort_axis;

/* ----------------------------- small helpers ----------------------------- */
static void *xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) { fputs("Out of memory\n", stderr); exit(1); }
    return p;
}

static void project(Service *s)      /* lat/lon -> flat km (city-scale approx) */
{
    s->x = (s->lon - LON0) * km_per_deg_lon;
    s->y = (s->lat - LAT0) * KM_PER_DEG_LAT;
}

static double dist2(double ax, double ay, double bx, double by)
{
    double dx = ax - bx, dy = ay - by;
    return dx * dx + dy * dy;
}

static const char *compass(double dx, double dy)
{
    static const char *N8[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
    if (fabs(dx) < 1e-9 && fabs(dy) < 1e-9) return "-";
    double a = atan2(dx, dy) * 180.0 / PI;      /* 0 = north, clockwise      */
    if (a < 0) a += 360.0;
    return N8[(int)((a + 22.5) / 45.0) % 8];
}

/* ============================== KD-TREE ================================== */
static KDNode *kd_new(const Service *s)
{
    KDNode *n = xmalloc(sizeof *n);
    n->svc = *s;
    n->left = n->right = NULL;
    return n;
}

/* Insert: compare on x at even depths, on y at odd depths. O(h)             */
static KDNode *kd_insert(KDNode *n, const Service *s, int depth)
{
    if (!n) { last_insert_depth = depth; return kd_new(s); }
    int go_left = (depth % 2 == 0) ? (s->x < n->svc.x) : (s->y < n->svc.y);
    if (go_left) n->left  = kd_insert(n->left,  s, depth + 1);
    else         n->right = kd_insert(n->right, s, depth + 1);
    return n;
}

static int cmp_axis(const void *a, const void *b)
{
    const Service *p = a, *q = b;
    double u = sort_axis == 0 ? p->x : p->y;
    double v = sort_axis == 0 ? q->x : q->y;
    return (u > v) - (u < v);
}

/* Balanced build: sort on the current axis, pick the MEDIAN as the node,
   recurse on the two halves with the other axis. Height = log2(n).          */
static KDNode *kd_build(Service *a, int lo, int hi, int depth)
{
    if (lo >= hi) return NULL;
    sort_axis = depth % 2;
    qsort(a + lo, (size_t)(hi - lo), sizeof(Service), cmp_axis);
    int mid = lo + (hi - lo) / 2;
    KDNode *n = kd_new(&a[mid]);
    n->left  = kd_build(a, lo,      mid, depth + 1);
    n->right = kd_build(a, mid + 1, hi,  depth + 1);
    return n;
}

static void kd_free(KDNode *n)
{
    if (!n) return;
    kd_free(n->left);
    kd_free(n->right);
    free(n);
}

static int kd_height(const KDNode *n)
{
    if (!n) return 0;
    int l = kd_height(n->left), r = kd_height(n->right);
    return 1 + (l > r ? l : r);
}

static void kd_count_types(const KDNode *n, int cnt[NTYPES])
{
    if (!n) return;
    cnt[n->svc.type]++;
    kd_count_types(n->left, cnt);
    kd_count_types(n->right, cnt);
}

static int kd_collect(const KDNode *n, Service *out, int i)   /* pre-order   */
{
    if (!n) return i;
    out[i++] = n->svc;
    i = kd_collect(n->left, out, i);
    return kd_collect(n->right, out, i);
}

/* ---- K-nearest search -------------------------------------------------- */
/* Keep the best K hits sorted by distance; a new point replaces the worst.  */
static void knn_consider(const KDNode *n, double d2)
{
    if (nhits == cur_k && d2 >= hits[nhits - 1].d2) return;
    int pos = (nhits < cur_k) ? nhits++ : nhits - 1;
    while (pos > 0 && hits[pos - 1].d2 > d2) { hits[pos] = hits[pos - 1]; pos--; }
    hits[pos].node = n;
    hits[pos].d2 = d2;
}

/* 1) go down the side of the splitting line that contains the query point
   2) on the way back, look at the OTHER side only if the splitting line is
      closer than the worst hit so far  (this is the pruning that saves time) */
static void knn(const KDNode *n, double qx, double qy, int depth)
{
    if (!n) return;
    visited++;
    if (type_filter < 0 || (int)n->svc.type == type_filter)
        knn_consider(n, dist2(qx, qy, n->svc.x, n->svc.y));

    double diff = (depth % 2 == 0) ? qx - n->svc.x : qy - n->svc.y;
    const KDNode *near_side = diff < 0 ? n->left  : n->right;
    const KDNode *far_side  = diff < 0 ? n->right : n->left;

    knn(near_side, qx, qy, depth + 1);
    if (nhits < cur_k || diff * diff < hits[nhits - 1].d2)
        knn(far_side, qx, qy, depth + 1);
}

/* ---- Range search: everything within radius r --------------------------- */
static int range(const KDNode *n, double qx, double qy, double r, int depth,
                 Hit *out, int cap, int cnt)
{
    if (!n) return cnt;
    visited++;
    double d2 = dist2(qx, qy, n->svc.x, n->svc.y);
    if (d2 <= r * r && cnt < cap &&
        (type_filter < 0 || (int)n->svc.type == type_filter)) {
        out[cnt].node = n;
        out[cnt].d2 = d2;
        cnt++;
    }
    double diff = (depth % 2 == 0) ? qx - n->svc.x : qy - n->svc.y;
    if (diff <= r)  cnt = range(n->left,  qx, qy, r, depth + 1, out, cap, cnt);
    if (diff >= -r) cnt = range(n->right, qx, qy, r, depth + 1, out, cap, cnt);
    return cnt;
}

static int cmp_hit(const void *a, const void *b)
{
    double u = ((const Hit *)a)->d2, v = ((const Hit *)b)->d2;
    return (u > v) - (u < v);
}

/* ============================ FILE HANDLING =============================== */
static int type_from_text(const char *t)
{
    for (int i = 0; i < NTYPES; i++) {
        const char *a = t, *b = TYPE_NAME[i];
        while (*a && *b && (*a | 32) == (*b | 32)) { a++; b++; }
        if (!*a && !*b) return i;
    }
    return -1;
}

static int save_file(void)
{
    Service *all = xmalloc((size_t)n_services * sizeof *all);
    int n = kd_collect(root, all, 0);
    /* Replace the database only after every write and close has succeeded. */
    const char *tmp = DATAFILE ".tmp";
    FILE *f = fopen(tmp, "w");
    if (!f) { perror("Could not open " DATAFILE ".tmp"); free(all); return 0; }
    int ok = fputs("type,name,lat,lon\n", f) >= 0;
    for (int i = 0; ok && i < n; i++)
        ok = fprintf(f, "%s,%s,%.17g,%.17g\n", TYPE_NAME[all[i].type],
                     all[i].name, all[i].lat, all[i].lon) >= 0;
    if (fclose(f) != 0) ok = 0;
    if (!ok) perror("Could not finish writing " DATAFILE ".tmp");
    free(all);
    if (ok) {
#ifdef _WIN32
        ok = MoveFileExA(tmp, DATAFILE, MOVEFILE_REPLACE_EXISTING) != 0;
        if (!ok) fprintf(stderr, "Could not replace " DATAFILE " (Windows error %lu).\n", (unsigned long)GetLastError());
#else
        ok = rename(tmp, DATAFILE) == 0;
        if (!ok) perror("Could not replace " DATAFILE);
#endif
    }
    if (!ok) remove(tmp);
    return ok;
}

static Service *load_file(int *count)
{
    *count = 0;
    FILE *f = fopen(DATAFILE, "r");
    if (!f) return NULL;
    int cap = 64, n = 0;
    Service *a = xmalloc((size_t)cap * sizeof *a);
    char line[200];
    while (fgets(line, sizeof line, f)) {
        /* Never interpret the tail of an oversized row as another service. */
        if (!strchr(line, '\n') && !feof(f)) {
            int c;
            while ((c = fgetc(f)) != '\n' && c != EOF) {}
            continue;
        }
        char t[24], name[48];
        double lat, lon;
        int end = 0;
        if (sscanf(line, " %23[^,],%47[^,],%lf,%lf %n", t, name, &lat, &lon, &end) != 4 ||
            !end || line[end] != '\0') continue;
        int ty = type_from_text(t);
        if (ty < 0 || !isfinite(lat) || !isfinite(lon) ||
            lat < 12.6 || lat > 13.3 || lon < 77.3 || lon > 77.9) continue;
        int visible = 0, valid = 1;
        for (const unsigned char *p = (const unsigned char *)name; *p; p++) {
            if (*p < 32 || *p == 127) valid = 0;
            if (!isspace(*p)) visible = 1;
        }
        if (!valid || !visible) continue;
        if (n == cap) {
            cap *= 2;
            Service *b = xmalloc((size_t)cap * sizeof *b);
            memcpy(b, a, (size_t)n * sizeof *a);
            free(a);
            a = b;
        }
        strcpy(a[n].name, name);
        a[n].type = (Type)ty;
        a[n].lat = lat;
        a[n].lon = lon;
        project(&a[n]);
        n++;
    }
    int failed = ferror(f);
    fclose(f);
    if (failed || n == 0) { free(a); return NULL; }
    *count = n;
    return a;
}

/* Built-in sample data (approximate coordinates, for demo only) */
static const struct { Type t; const char *name; double lat, lon; } SAMPLE[] = {
    { HOSPITAL, "Victoria Hospital",               12.9634, 77.5740 },
    { HOSPITAL, "Bowring & Lady Curzon Hospital",  12.9860, 77.6040 },
    { HOSPITAL, "NIMHANS",                         12.9434, 77.5963 },
    { HOSPITAL, "St. John's Medical College Hosp.",12.9302, 77.6199 },
    { HOSPITAL, "Manipal Hospital (Old Airport Rd)",12.9582,77.6489 },
    { HOSPITAL, "M.S. Ramaiah Memorial Hospital",  13.0303, 77.5647 },
    { HOSPITAL, "Apollo Hospital (Bannerghatta Rd)",12.8954,77.5985 },
    { HOSPITAL, "BGS Gleneagles Global Hospital",  12.9008, 77.4851 },
    { HOSPITAL, "Sagar Hospital (Kumaraswamy Lyt)",12.8929, 77.5547 },
    { HOSPITAL, "Jayadeva Institute of Cardiology",12.9178, 77.5993 },
    { HOSPITAL, "Columbia Asia (Yeshwanthpur)",    13.0250, 77.5460 },
    { HOSPITAL, "Mallya Hospital",                 12.9672, 77.5970 },
    { HOSPITAL, "KC General Hospital",             13.0033, 77.5704 },
    { HOSPITAL, "Aster CMI Hospital",              13.0563, 77.5944 },
    { HOSPITAL, "Kengeri Govt. Hospital",          12.9150, 77.4830 },
    { POLICE,   "Cubbon Park Police Station",      12.9786, 77.5970 },
    { POLICE,   "Kengeri Police Station",          12.9154, 77.4837 },
    { POLICE,   "Jnanabharathi Police Station",    12.9447, 77.5040 },
    { POLICE,   "Rajarajeshwari Nagar Police Stn", 12.9275, 77.5185 },
    { POLICE,   "Banashankari Police Station",     12.9250, 77.5560 },
    { POLICE,   "Jayanagar Police Station",        12.9300, 77.5830 },
    { POLICE,   "Koramangala Police Station",      12.9340, 77.6220 },
    { POLICE,   "Indiranagar Police Station",      12.9780, 77.6400 },
    { POLICE,   "Malleswaram Police Station",      13.0030, 77.5700 },
    { POLICE,   "Yeshwanthpur Police Station",     13.0230, 77.5530 },
    { POLICE,   "Basavanagudi Police Station",     12.9420, 77.5750 },
    { FIRE,     "Fire Station - Kengeri",          12.9140, 77.4870 },
    { FIRE,     "Fire Station - Rajajinagar",      12.9980, 77.5520 },
    { FIRE,     "Fire Station - Jayanagar",        12.9260, 77.5830 },
    { FIRE,     "Fire Station - Koramangala",      12.9350, 77.6190 },
    { FIRE,     "Fire Station - Hebbal",           13.0350, 77.5930 },
    { FIRE,     "Fire Station - Central",          12.9700, 77.5750 },
    { PHARMACY, "Pharmacy - Kengeri",              12.9170, 77.4840 },
    { PHARMACY, "Pharmacy - RR Nagar",             12.9270, 77.5190 },
    { PHARMACY, "Pharmacy - Jayanagar",            12.9250, 77.5830 },
    { PHARMACY, "Pharmacy - Koramangala",          12.9352, 77.6245 },
    { PHARMACY, "Pharmacy - MG Road",              12.9755, 77.6066 },
    { PHARMACY, "Pharmacy - Indiranagar",          12.9784, 77.6408 },
    { PHARMACY, "Pharmacy - Malleswaram",          13.0020, 77.5690 },
    { PHARMACY, "Pharmacy - Yeshwanthpur",         13.0240, 77.5400 },
};
#define N_SAMPLE ((int)(sizeof SAMPLE / sizeof SAMPLE[0]))

static void init_data(void)
{
    int n = 0;
    Service *a = load_file(&n);
    if (!a) {                                        /* no file: use samples */
        n = N_SAMPLE;
        a = xmalloc((size_t)n * sizeof *a);
        for (int i = 0; i < n; i++) {
            strcpy(a[i].name, SAMPLE[i].name);
            a[i].type = SAMPLE[i].t;
            a[i].lat = SAMPLE[i].lat;
            a[i].lon = SAMPLE[i].lon;
            project(&a[i]);
        }
    }
    root = kd_build(a, 0, n, 0);
    n_services = n;
    free(a);
}

/* ============================ INPUT / OUTPUT ============================== */
static void read_line(const char *prompt, char *buf, size_t n)
{
    char tmp[256];
    fputs(prompt, stdout);
    fflush(stdout);
    if (!fgets(tmp, sizeof tmp, stdin)) {            /* Ctrl-D / end of input */
        putchar('\n');
        kd_free(root);
        exit(0);
    }
    if (!strchr(tmp, '\n')) {                        /* discard over-long line */
        int c;
        while ((c = getchar()) != '\n' && c != EOF) {}
    }
    tmp[strcspn(tmp, "\r\n")] = '\0';
    size_t len = strlen(tmp);
    if (len > n - 1) len = n - 1;
    memcpy(buf, tmp, len);
    buf[len] = '\0';
}

static int read_int(const char *prompt, int lo, int hi)
{
    char b[64];
    for (;;) {
        read_line(prompt, b, sizeof b);
        char *e;
        errno = 0;
        long v = strtol(b, &e, 10);
        int converted = e != b && errno != ERANGE;
        while (isspace((unsigned char)*e)) e++;
        if (converted && *e == '\0' && v >= lo && v <= hi) return (int)v;
        printf("  Please enter a whole number from %d to %d.\n", lo, hi);
    }
}

static double read_double(const char *prompt, double lo, double hi)
{
    char b[64];
    for (;;) {
        read_line(prompt, b, sizeof b);
        char *e;
        errno = 0;
        double v = strtod(b, &e);
        int converted = e != b && errno != ERANGE;
        while (isspace((unsigned char)*e)) e++;
        if (converted && *e == '\0' && isfinite(v) && v >= lo && v <= hi) return v;
        printf("  Please enter a number from %g to %g.\n", lo, hi);
    }
}

static void pause_screen(void)
{
    char t[8];
    read_line("  Press Enter to go back to the menu...", t, sizeof t);
}

static void clear_screen(void) { fputs("\033[2J\033[H", stdout); fflush(stdout); }

static void hline(void)
{
    putchar('+');
    for (int i = 0; i < UI_W; i++) putchar('-');
    puts("+");
}

static void boxed(const char *color, const char *text)          /* centred   */
{
    int len = (int)strlen(text);
    if (len > UI_W) len = UI_W;
    int left = (UI_W - len) / 2, right = UI_W - len - left;
    printf("|%*s%s%.*s%s%*s|\n", left, "", color, UI_W, text, RESET, right, "");
}

static void boxed_left(const char *color, const char *text)     /* left      */
{
    printf("| %s%-*.*s%s |\n", color, UI_W - 2, UI_W - 2, text, RESET);
}

/* ================================= MAP ==================================== */
typedef struct { double minx, maxx, miny, maxy; } Bounds;
static char          g_sym[MAP_H][MAP_W];
static unsigned char g_sty[MAP_H][MAP_W];   /* 0 empty,1-4 type,5 you,6 ring, +16 = highlighted */
static double        m_cx, m_cy, m_kc, m_ky;

static void bounds_rec(const KDNode *n, Bounds *b)
{
    if (!n) return;
    if (n->svc.x < b->minx) b->minx = n->svc.x;
    if (n->svc.x > b->maxx) b->maxx = n->svc.x;
    if (n->svc.y < b->miny) b->miny = n->svc.y;
    if (n->svc.y > b->maxy) b->maxy = n->svc.y;
    bounds_rec(n->left, b);
    bounds_rec(n->right, b);
}

static void plot(double x, double y, char sym, int sty)
{
    int c = (int)floor((x - m_cx) / m_kc + MAP_W / 2.0);
    int r = (int)floor(MAP_H / 2.0 - (y - m_cy) / m_ky);
    if (c < 0 || c >= MAP_W || r < 0 || r >= MAP_H) return;
    g_sym[r][c] = sym;
    g_sty[r][c] = (unsigned char)sty;
}

static void plot_all(const KDNode *n)
{
    if (!n) return;
    plot(n->svc.x, n->svc.y, TYPE_SYM[n->svc.type], 1 + (int)n->svc.type);
    plot_all(n->left);
    plot_all(n->right);
}

static void draw_map(const Hit *res, int nres, double radius)
{
    Bounds b = { my_x, my_x, my_y, my_y };
    bounds_rec(root, &b);
    if (radius > 0) {
        if (my_x - radius < b.minx) b.minx = my_x - radius;
        if (my_x + radius > b.maxx) b.maxx = my_x + radius;
        if (my_y - radius < b.miny) b.miny = my_y - radius;
        if (my_y + radius > b.maxy) b.maxy = my_y + radius;
    }
    double rx = (b.maxx - b.minx) * 1.08 + 0.6;
    double ry = (b.maxy - b.miny) * 1.08 + 0.6;
    m_cx = (b.minx + b.maxx) / 2;
    m_cy = (b.miny + b.maxy) / 2;
    m_kc = fmax(rx / MAP_W, ry / (2.0 * MAP_H));   /* a text row is ~2x as tall as a column */
    m_ky = 2.0 * m_kc;

    memset(g_sym, ' ', sizeof g_sym);
    memset(g_sty, 0, sizeof g_sty);

    if (radius > 0) {                                /* dotted search circle  */
        for (int r = 0; r < MAP_H; r++)
            for (int c = 0; c < MAP_W; c++) {
                double dx = m_cx + (c + 0.5 - MAP_W / 2.0) * m_kc - my_x;
                double dy = m_cy + (MAP_H / 2.0 - r - 0.5) * m_ky - my_y;
                double d = sqrt(dx * dx + dy * dy);
                if (d < 1e-9) continue;
                double tol = 0.5 * (fabs(dx) * m_kc + fabs(dy) * m_ky) / d;
                if (fabs(d - radius) <= tol) { g_sym[r][c] = '.'; g_sty[r][c] = 6; }
            }
    }
    plot_all(root);
    for (int i = 0; i < nres; i++)                   /* highlight the results */
        plot(res[i].node->svc.x, res[i].node->svc.y,
             TYPE_SYM[res[i].node->svc.type], 16 + 1 + (int)res[i].node->svc.type);
    plot(my_x, my_y, '@', 5);                        /* you are here          */

    putchar('+');
    for (int i = 0; i < MAP_W; i++) putchar('-');
    puts("+  N ^");
    for (int r = 0; r < MAP_H; r++) {
        putchar('|');
        for (int c = 0; c < MAP_W; c++) {
            int s = g_sty[r][c], base = s & 15, hl = s >= 16;
            if (s == 0) { putchar(' '); continue; }
            const char *col = base >= 1 && base <= 4 ? TYPE_COL[base - 1]
                            : base == 5 ? MAGENTA BOLD : DIM;
            printf("%s%s%c%s", hl ? REV BOLD : "", col, g_sym[r][c], RESET);
        }
        puts("|");
    }
    putchar('+');
    for (int i = 0; i < MAP_W; i++) putchar('-');
    puts("+");
    printf(MAGENTA "@" RESET " You  " RED "H" RESET " Hospital  " BLUE "P" RESET
           " Police  " YELLOW "F" RESET " Fire  " GREEN "R" RESET " Pharmacy  "
           REV "x" RESET " = result%s\n", radius > 0 ? "  . = radius" : "");
    printf(DIM "Scale: 1 column = %.2f km, 1 row = %.2f km" RESET "\n", m_kc, m_ky);
}

/* ============================== SCREENS =================================== */
static void set_location(const char *place, double lat, double lon)
{
    strncpy(my_place, place, sizeof my_place - 1);
    my_place[sizeof my_place - 1] = '\0';
    my_lat = lat;
    my_lon = lon;
    my_x = (lon - LON0) * km_per_deg_lon;
    my_y = (lat - LAT0) * KM_PER_DEG_LAT;
}

static void menu_row(const char *left, const char *right)       /* 2 columns */
{
    char buf[UI_W + 1];
    snprintf(buf, sizeof buf, "%-27s%s", left, right);
    boxed_left(BOLD, buf);
}

static void draw_home(void)
{
    char buf[128];
    int cnt[NTYPES] = { 0 };
    kd_count_types(root, cnt);
    int h = kd_height(root), ideal = 0;
    while ((1 << ideal) < n_services + 1) ideal++;

    clear_screen();
    hline();
    boxed(BOLD CYAN, "ResQ-Locator : NEAREST EMERGENCY SERVICES FINDER");
    boxed(DIM, "Data structure used : 2-D KD-Tree");
    hline();
    snprintf(buf, sizeof buf, "Your location : %s (%.4f N, %.4f E)", my_place, my_lat, my_lon);
    boxed_left("", buf);
    snprintf(buf, sizeof buf, "Database      : %d services   H:%d  P:%d  F:%d  R:%d",
             n_services, cnt[HOSPITAL], cnt[POLICE], cnt[FIRE], cnt[PHARMACY]);
    boxed_left("", buf);
    snprintf(buf, sizeof buf, "KD-tree       : height %d (a perfectly balanced tree = %d)", h, ideal);
    boxed_left("", buf);
    hline();
    menu_row("[1] Set my location",     "[5] Show map of all services");
    menu_row("[2] Find nearest (K-NN)",  "[6] View the KD-tree structure");
    menu_row("[3] Search within radius", "[7] Speed test vs brute force");
    menu_row("[4] Add a new service",    "[0] Exit");
    hline();
    boxed_left(YELLOW, "Demo data with approximate coordinates.");
    boxed_left(YELLOW, "In a real emergency, dial 112.");
    hline();
}

static void do_set_location(void)
{
    static const struct { const char *name; double lat, lon; } P[] = {
        { "RVCE, Mysore Road",  12.9237, 77.4989 },
        { "Majestic (KSR Stn)", 12.9767, 77.5713 },
        { "MG Road",            12.9755, 77.6066 },
        { "Koramangala",        12.9352, 77.6245 },
        { "Jayanagar 4th Blk",  12.9250, 77.5838 },
        { "Malleswaram",        13.0035, 77.5643 },
        { "Indiranagar",        12.9784, 77.6408 },
    };
    puts("\n  Choose your location:");
    for (int i = 0; i < 7; i++) printf("   [%d] %s\n", i + 1, P[i].name);
    puts("   [8] Enter latitude / longitude myself");
    int c = read_int("  Choice: ", 1, 8);
    if (c <= 7) { set_location(P[c - 1].name, P[c - 1].lat, P[c - 1].lon); return; }
    double lat = read_double("  Latitude  (12.6 to 13.3): ", 12.6, 13.3);
    double lon = read_double("  Longitude (77.3 to 77.9): ", 77.3, 77.9);
    set_location("Custom location", lat, lon);
}

static int ask_type(void)
{
    puts("\n  Type:  [0] Any   [1] Hospital   [2] Police   [3] Fire   [4] Pharmacy");
    return read_int("  Choose type: ", 0, 4) - 1;        /* -1 = any          */
}

static void show_results(const char *title, const Hit *res, int nres, double radius)
{
    clear_screen();
    hline();
    boxed(BOLD, title);
    hline();
    if (nres == 0) {
        boxed_left("", "No matching service found.");
    } else {
        printf("| %-2s %-33s %-9s %10s  %-3s |\n", "#", "Service", "Type", "Distance", "Dir");
        for (int i = 0; i < nres && i < 8; i++) {
            const Service *s = &res[i].node->svc;
            printf("| %-2d %-33.33s %s%-9s%s %7.2f km  %-3s |\n", i + 1, s->name,
                   TYPE_COL[s->type], TYPE_NAME[s->type], RESET, sqrt(res[i].d2),
                   compass(s->x - my_x, s->y - my_y));
        }
        if (nres > 8) {
            char more[64];
            snprintf(more, sizeof more, "... and %d more (all shown on the map)", nres - 8);
            boxed_left(DIM, more);
        }
    }
    hline();
    char st[128];
    snprintf(st, sizeof st, "KD-tree examined %d of %d nodes  (brute force would check %d)",
             visited, n_services, n_services);
    boxed_left(GREEN, st);
    hline();
    draw_map(res, nres, radius);
}

static void do_nearest(void)
{
    type_filter = ask_type();
    cur_k = read_int("  How many results? (1 = only the nearest, max 5): ", 1, MAXK);
    nhits = 0;
    visited = 0;
    knn(root, my_x, my_y, 0);

    char title[96];
    snprintf(title, sizeof title, "NEAREST %d  %s  to  %s", cur_k,
             type_filter < 0 ? "SERVICE(S)" : TYPE_NAME[type_filter], my_place);
    show_results(title, hits, nhits, 0);
    pause_screen();
}

static void do_range(void)
{
    type_filter = ask_type();
    double r = read_double("  Radius in km (0.5 to 20): ", 0.5, 20.0);
    Hit *out = xmalloc((size_t)n_services * sizeof *out);
    visited = 0;
    int cnt = range(root, my_x, my_y, r, 0, out, n_services, 0);
    qsort(out, (size_t)cnt, sizeof *out, cmp_hit);

    char title[96];
    snprintf(title, sizeof title, "%s within %.1f km of %s",
             type_filter < 0 ? "ALL SERVICES" : TYPE_NAME[type_filter], r, my_place);
    show_results(title, out, cnt, r);
    free(out);
    pause_screen();
}

static void do_add(void)
{
    Service s;
    memset(&s, 0, sizeof s);
    puts("\n  --- Add a new service (inserted into the KD-tree) ---");
    read_line("  Name (blank to cancel): ", s.name, sizeof s.name);
    for (unsigned char *p = (unsigned char *)s.name; *p; p++)
        if (*p < 32 || *p == 127 || *p == ',') *p = ' ';
    size_t start = strspn(s.name, " ");
    memmove(s.name, s.name + start, strlen(s.name + start) + 1);
    size_t len = strlen(s.name);
    while (len && s.name[len - 1] == ' ') s.name[--len] = '\0';
    if (s.name[0] == '\0') return;
    puts("  Type:  [1] Hospital   [2] Police   [3] Fire   [4] Pharmacy");
    s.type = (Type)(read_int("  Choose type: ", 1, 4) - 1);
    s.lat = read_double("  Latitude  (12.6 to 13.3): ", 12.6, 13.3);
    s.lon = read_double("  Longitude (77.3 to 77.9): ", 77.3, 77.9);
    project(&s);

    root = kd_insert(root, &s, 0);
    n_services++;
    printf("\n  Inserted \"%s\" at depth %d of the KD-tree.\n", s.name, last_insert_depth);
    if (save_file()) puts("  Saved to " DATAFILE ".");
    else             puts("  (Could not write " DATAFILE " - changes are kept for this run only.)");
    pause_screen();
}

/* Sideways print: root on the left, upper branch = right child, lower = left */
static void print_tree(const KDNode *n, int depth, int maxdepth)
{
    if (!n) return;
    if (depth >= maxdepth) { printf("%*s...\n", depth * 4, ""); return; }
    print_tree(n->right, depth + 1, maxdepth);
    printf("%*s", depth * 4, "");
    if (depth % 2 == 0) printf(CYAN "[X] lon %.4f" RESET " %.24s\n", n->svc.lon, n->svc.name);
    else                printf(YELLOW "[Y] lat %.4f" RESET " %.24s\n", n->svc.lat, n->svc.name);
    print_tree(n->left, depth + 1, maxdepth);
}

static void do_view_tree(void)
{
    int levels = read_int("\n  How many levels to display? (1-5): ", 1, 5);
    clear_screen();
    puts(BOLD "KD-TREE  (root on the left)" RESET);
    puts("Even levels split on LONGITUDE [X] (vertical line), odd levels on LATITUDE [Y]");
    puts("Upper branch = right child (>= split value), lower branch = left child (<= split)\n");
    print_tree(root, 0, levels);

    int h = kd_height(root), ideal = 0;
    while ((1 << ideal) < n_services + 1) ideal++;
    printf("\nNodes: %d   Height: %d   Ideal height: %d\n", n_services, h, ideal);
    if (h > ideal) {
        char a[8];
        read_line("Tree is unbalanced (due to inserts). Rebuild balanced now? (y/n): ", a, sizeof a);
        if (a[0] == 'y' || a[0] == 'Y') {
            Service *all = xmalloc((size_t)n_services * sizeof *all);
            int n = kd_collect(root, all, 0);
            kd_free(root);
            root = kd_build(all, 0, n, 0);
            free(all);
            printf("Rebuilt. New height = %d\n", kd_height(root));
        }
    }
    pause_screen();
}

static void do_map(void)
{
    clear_screen();
    hline();
    boxed(BOLD, "MAP OF ALL SERVICES");
    hline();
    draw_map(NULL, 0, 0);
    pause_screen();
}

static double r01(void) { return (double)rand() / ((double)RAND_MAX + 1.0); }

static void do_speedtest(void)
{
    const int N = 10000, Q = 2000;
    puts("\n  Building a KD-tree of 10,000 random services and running 2,000 random");
    puts("  nearest-service queries, then repeating them by brute force...\n");

    Service *pts = xmalloc((size_t)N * sizeof *pts);
    srand(2026);
    for (int i = 0; i < N; i++) {
        pts[i].x = (r01() * 2 - 1) * 20.0;
        pts[i].y = (r01() * 2 - 1) * 20.0;
        pts[i].type = (Type)(rand() % NTYPES);
        pts[i].lat = LAT0 + pts[i].y / KM_PER_DEG_LAT;
        pts[i].lon = LON0 + pts[i].x / km_per_deg_lon;
        strcpy(pts[i].name, "synthetic");
    }
    KDNode *tree = kd_build(pts, 0, N, 0);
    double *qx = xmalloc((size_t)Q * sizeof *qx), *qy = xmalloc((size_t)Q * sizeof *qy);
    double *kd_d = xmalloc((size_t)Q * sizeof *kd_d), *bf_d = xmalloc((size_t)Q * sizeof *bf_d);
    for (int q = 0; q < Q; q++) { qx[q] = (r01() * 2 - 1) * 20.0; qy[q] = (r01() * 2 - 1) * 20.0; }

    int saved_filter = type_filter, saved_k = cur_k;
    type_filter = -1;
    cur_k = 1;
    long long total_visited = 0;

    clock_t t0 = clock();
    for (int q = 0; q < Q; q++) {
        nhits = 0;
        visited = 0;
        knn(tree, qx[q], qy[q], 0);
        total_visited += visited;
        kd_d[q] = hits[0].d2;
    }
    double kd_ms = 1000.0 * (double)(clock() - t0) / CLOCKS_PER_SEC;

    t0 = clock();
    for (int q = 0; q < Q; q++) {
        double best = 1e300;
        for (int i = 0; i < N; i++) {
            double d = dist2(qx[q], qy[q], pts[i].x, pts[i].y);
            if (d < best) best = d;
        }
        bf_d[q] = best;
    }
    double bf_ms = 1000.0 * (double)(clock() - t0) / CLOCKS_PER_SEC;

    int mismatch = 0;
    for (int q = 0; q < Q; q++) if (fabs(kd_d[q] - bf_d[q]) > 1e-9) mismatch++;

    printf("  KD-tree height               : %d\n", kd_height(tree));
    printf("  KD-tree  nodes per query     : %.1f   (total time %.1f ms)\n",
           (double)total_visited / Q, kd_ms);
    printf("  Brute force nodes per query  : %d   (total time %.1f ms)\n", N, bf_ms);
    printf("  Queries where answers differ : %d   (0 = KD-tree is correct)\n", mismatch);
    printf("  Nodes checked: about %.0fx fewer\n", (double)N / ((double)total_visited / Q));

    type_filter = saved_filter;
    cur_k = saved_k;
    kd_free(tree);
    free(pts); free(qx); free(qy); free(kd_d); free(bf_d);
    puts("");
    pause_screen();
}

/* ================================= MAIN =================================== */
int main(void)
{
    enable_ansi();
    km_per_deg_lon = 111.32 * cos(LAT0 * PI / 180.0);
    init_data();
    set_location("RVCE, Mysore Road", 12.9237, 77.4989);

    for (;;) {
        draw_home();
        switch (read_int("  Choose an option: ", 0, 7)) {
            case 1: do_set_location(); break;
            case 2: do_nearest();      break;
            case 3: do_range();        break;
            case 4: do_add();          break;
            case 5: do_map();          break;
            case 6: do_view_tree();    break;
            case 7: do_speedtest();    break;
            case 0:
                kd_free(root);
                puts("\n  Stay safe. Goodbye!");
                return 0;
        }
    }
}
