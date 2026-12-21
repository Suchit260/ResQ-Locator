/*
 * ============================================================================
 *  ResQ-Locator WEB : Nearest Emergency Services Finder in the browser
 *  Course   : Data Structures and Applications  (Experiential Learning)
 *  Core DS  : 2-D KD-Tree  (axis 0 = longitude -> x,  axis 1 = latitude -> y)
 *
 *  How it works
 *    browser  --(HTTP request)-->  this C program  --(KD-tree search)-->
 *    browser  <--(HTML page)-----  this C program
 *
 *  - The BACK END is this single C file. It opens a tiny web server on your
 *    own computer (127.0.0.1 only), runs the KD-tree search and writes the
 *    answer as an HTML page.
 *  - The FRONT END uses HTML, CSS and map.js for SVG zoom and label layout.
 *    forms send the question to the server, links on the map send the clicked
 *    point, and the map itself is an SVG drawn by the C code.
 *  - The KD-tree engine (structures, insert, balanced build, K-nearest, range
 *    search, CSV load/save, sample data) is copied UNCHANGED from the terminal
 *    program resq_locator.c. Only the section "WEB LAYER" below is new.
 *
 *  Compile :  gcc resq_web.c -o resq_web -lm
 *             (Windows / MinGW: gcc resq_web.c -o resq_web.exe -lws2_32 -lm)
 *  Run     :  ./resq_web            then open  http://localhost:8080
 *             ./resq_web 9000       to use another port
 *  Needs   :  style.css and map.js in the same folder (run from that folder)
 *  Data    :  services.csv  (type,name,lat,lon)  - same file as the terminal
 *             program; created when you add a service
 *
 *  NOTE: the built-in coordinates are approximate sample data for a demo.
 *        In a real emergency dial 112.
 * ============================================================================
 */
#if !defined(_WIN32) && !defined(__APPLE__)
#define _POSIX_C_SOURCE 200809L          /* expose sockets under strict -std=c99 */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <stdarg.h>
#include <ctype.h>
#include <errno.h>
#include <limits.h>

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#elif defined(_WIN32)
#include <winsock2.h>
#include <windows.h>
typedef SOCKET sock_t;
#define CLOSE_SOCK  closesocket
#define BAD_SOCK    INVALID_SOCKET
#else
#include <unistd.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
typedef int sock_t;
#define CLOSE_SOCK  close
#define BAD_SOCK    (-1)
#endif

/* ------------------------------ constants -------------------------------- */
#define PI              3.14159265358979323846
#define LAT0            12.97          /* city centre (Bengaluru)             */
#define LON0            77.59
#define KM_PER_DEG_LAT  110.57
#define DATAFILE        "services.csv"
#define MAXK            5

/* ====================== KD-TREE ENGINE (same as terminal) ================= */
/* ------------------------------ data types ------------------------------- */
typedef enum { HOSPITAL, POLICE, FIRE, PHARMACY, NTYPES } Type;
static const char *TYPE_NAME[NTYPES] = { "Hospital", "Police", "Fire", "Pharmacy" };
static const char  TYPE_SYM[NTYPES]  = { 'H', 'P', 'F', 'R' };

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

static double  my_x, my_y;                     /* projected user location    */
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

/* ---- map helpers and set_location(), also unchanged from the terminal program ---- */
typedef struct { double minx, maxx, miny, maxy; } Bounds;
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

static void set_location(const char *place, double lat, double lon)
{
    strncpy(my_place, place, sizeof my_place - 1);
    my_place[sizeof my_place - 1] = '\0';
    my_x = (lon - LON0) * km_per_deg_lon;
    my_y = (lat - LAT0) * KM_PER_DEG_LAT;
}

/* ============================== WEB LAYER ================================= */
/* Everything below is new code that only exists in the web version.          */

#define PORT_DEFAULT  8080
#define REQ_MAX       16384            /* biggest request we accept (bytes)   */
#define BODY_MAX      4096             /* biggest form body we accept         */
#define MAP_PW        760              /* map size in SVG units               */
#define MAP_PH        540
#define CELLS_X       36               /* invisible click grid over the map   */
#define CELLS_Y       26
#define LAT_MIN       12.6
#define LAT_MAX       13.3
#define LON_MIN       77.3
#define LON_MAX       77.9
#define MAX_SPLITS    6

static const char *SLUG[NTYPES] = { "hospital", "police", "fire", "pharmacy" };

static const struct { const char *name; double lat, lon; } PLACE[] = {
    { "RVCE, Mysore Road",  12.9237, 77.4989 },
    { "Majestic (KSR Stn)", 12.9767, 77.5713 },
    { "MG Road",            12.9755, 77.6066 },
    { "Koramangala",        12.9352, 77.6245 },
    { "Jayanagar 4th Blk",  12.9250, 77.5838 },
    { "Malleswaram",        13.0035, 77.5643 },
    { "Indiranagar",        12.9784, 77.6408 },
};
#define N_PLACE ((int)(sizeof PLACE / sizeof PLACE[0]))

/* ---------------------- growable text buffer for pages --------------------- */
typedef struct { char *p; size_t len, cap; } Buf;

static void bgrow(Buf *b, size_t extra)
{
    if (b->len + extra + 1 <= b->cap) return;
    size_t c = b->cap ? b->cap : 4096;
    while (c < b->len + extra + 1) c *= 2;
    char *np = realloc(b->p, c);
    if (!np) { fputs("Out of memory\n", stderr); exit(1); }
    b->p = np;
    b->cap = c;
}

static void bput(Buf *b, const char *s)
{
    size_t n = strlen(s);
    bgrow(b, n);
    memcpy(b->p + b->len, s, n + 1);
    b->len += n;
}

#if defined(__GNUC__)
static void bf(Buf *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#endif
static void bf(Buf *b, const char *fmt, ...)         /* printf into the buffer */
{
    char tmp[1024];
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n >= 0 && (size_t)n < sizeof tmp) {
        bput(b, tmp);
    } else if (n >= 0) {
        char *big = xmalloc((size_t)n + 1);
        vsnprintf(big, (size_t)n + 1, fmt, ap2);
        bput(b, big);
        free(big);
    }
    va_end(ap2);
}

static void besc(Buf *b, const char *s)             /* HTML-escape user text  */
{
    for (; *s; s++) {
        switch (*s) {
            case '&':  bput(b, "&amp;");  break;
            case '<':  bput(b, "&lt;");   break;
            case '>':  bput(b, "&gt;");   break;
            case '"':  bput(b, "&quot;"); break;
            case '\'': bput(b, "&#39;");  break;
            default:   bgrow(b, 1); b->p[b->len++] = *s; b->p[b->len] = '\0';
        }
    }
}

/* ------------------------------ the question ------------------------------- */
/* Every search is described by these values; they travel in the URL, so a
   result page can be bookmarked and the server needs no session memory.      */
typedef struct {
    double lat, lon;          /* where the user is                            */
    int    radius_mode;       /* 0 = nearest K, 1 = everything within radius  */
    int    type;              /* -1 = any, else Type                          */
    int    k;                 /* 1..MAXK                                      */
    double r;                 /* km, 0.5..20                                  */
    int    splits;            /* KD-tree levels drawn as lines on the map     */
    int    zoom;              /* 1 = map zoomed in on the results             */
} Query;

static void query_defaults(Query *q)
{
    q->lat = PLACE[0].lat;
    q->lon = PLACE[0].lon;
    q->radius_mode = 0;
    q->type = -1;
    q->k = 3;
    q->r = 5.0;
    q->splits = 0;
    q->zoom = 0;
}

/* ------------------------- reading values from URLs ------------------------ */
static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c = (char)tolower((unsigned char)c);
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

/* Decode before checking capacity: %HH uses three bytes for one character.
   Return 1 for a value, 0 if absent, -1 for invalid/oversized input. Invalid
   values are empty, so existing field validators reject them. */
static int param(const char *qs, const char *key, char *out, size_t n)
{
    size_t kl = strlen(key);
    const char *p = qs;
    while (p && *p) {
        if (strncmp(p, key, kl) == 0 && p[kl] == '=') {
            const char *v = p + kl + 1;
            size_t len = strcspn(v, "&");
            size_t used = 0;
            if (!n) return -1;
            for (size_t i = 0; i < len; i++) {
                unsigned char c = (unsigned char)v[i];
                if (c == '+') c = ' ';
                else if (c == '%') {
                    if (i + 2 >= len || hexval(v[i + 1]) < 0 || hexval(v[i + 2]) < 0) {
                        out[0] = '\0';
                        return -1;
                    }
                    c = (unsigned char)(hexval(v[i + 1]) * 16 + hexval(v[i + 2]));
                    i += 2;
                }
                if (c == 0 || used + 1 >= n) {
                    out[0] = '\0';
                    return -1;
                }
                out[used++] = (char)c;
            }
            out[used] = '\0';
            return 1;
        }
        p = strchr(p, '&');
        if (p) p++;
    }
    return 0;
}

static int parse_double(const char *s, double lo, double hi, double *out)
{
    char *e;
    errno = 0;
    double v = strtod(s, &e);
    if (e == s || errno == ERANGE) return 0;
    while (isspace((unsigned char)*e)) e++;
    if (*e != '\0' || !isfinite(v) || !(v >= lo && v <= hi)) return 0;
    *out = v;
    return 1;
}

static int parse_int(const char *s, int lo, int hi, int *out)
{
    char *e;
    errno = 0;
    long v = strtol(s, &e, 10);
    if (e == s || errno == ERANGE) return 0;
    while (isspace((unsigned char)*e)) e++;
    if (*e != '\0' || v < lo || v > hi) return 0;
    *out = (int)v;
    return 1;
}

/* Fill q from "lat=..&lon=..&mode=..&type=..&k=..&r=..&splits=..".
   Anything missing keeps its default; anything wrong adds a message to errs
   (fixed text only, so it is safe to print without escaping).                */
static void parse_query(const char *qs, Query *q, Buf *errs)
{
    char v[64];
    query_defaults(q);

    int has_lat = param(qs, "lat", v, sizeof v);
    double lat = q->lat, lon = q->lon;
    int ok_lat = !has_lat || parse_double(v, LAT_MIN, LAT_MAX, &lat);
    int has_lon = param(qs, "lon", v, sizeof v);
    int ok_lon = !has_lon || parse_double(v, LON_MIN, LON_MAX, &lon);
    if (!ok_lat) bput(errs, "<li>Latitude must be a number from 12.6 to 13.3.</li>");
    if (!ok_lon) bput(errs, "<li>Longitude must be a number from 77.3 to 77.9.</li>");
    if (ok_lat && ok_lon) { q->lat = lat; q->lon = lon; }
    else bput(errs, "<li>The default location (RVCE) is shown instead.</li>");

    if (param(qs, "mode", v, sizeof v)) {
        if (!strcmp(v, "radius")) q->radius_mode = 1;
        else if (strcmp(v, "nearest")) bput(errs, "<li>Unknown search mode.</li>");
    }
    if (param(qs, "type", v, sizeof v) && strcmp(v, "any")) {
        int t = type_from_text(v);
        if (t < 0) bput(errs, "<li>Unknown service type.</li>");
        else q->type = t;
    }
    if (param(qs, "k", v, sizeof v) && !parse_int(v, 1, MAXK, &q->k))
        bput(errs, "<li>How many results must be a whole number from 1 to 5.</li>");
    if (param(qs, "r", v, sizeof v) && !parse_double(v, 0.5, 20.0, &q->r))
        bput(errs, "<li>Radius must be a number from 0.5 to 20 km.</li>");
    if (param(qs, "splits", v, sizeof v) && !parse_int(v, 0, MAX_SPLITS, &q->splits))
        bput(errs, "<li>Split lines must be a whole number from 0 to 6.</li>");
    if (param(qs, "zoom", v, sizeof v)) {
        if (!strcmp(v, "1")) q->zoom = 1;
        else if (strcmp(v, "0")) bput(errs, "<li>Zoom must be 0 or 1.</li>");
    }
}

/* The parts of q that are not the location, as URL text (defaults left out).
   amp is "&amp;" inside HTML and "&" inside an HTTP header.                  */
static void query_suffix(const Query *q, char *out, size_t n, const char *amp)
{
    size_t len = 0;
    out[0] = '\0';
#define ADD(...) do { if (len < n) { int w_ = snprintf(out + len, n - len, __VA_ARGS__); \
                       if (w_ > 0) len += (size_t)w_; } } while (0)
    if (q->radius_mode)  ADD("%smode=radius", amp);
    if (q->type >= 0)    ADD("%stype=%s", amp, SLUG[q->type]);
    if (q->k != 3)       ADD("%sk=%d", amp, q->k);
    if (q->r != 5.0)     ADD("%sr=%g", amp, q->r);
    if (q->splits)       ADD("%ssplits=%d", amp, q->splits);
    if (q->zoom)         ADD("%szoom=1", amp);
#undef ADD
    if (len >= n) out[n - 1] = '\0';
}

static double clampd(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }

static const char *place_name(const Query *q)
{
    for (int i = 0; i < N_PLACE; i++)
        if (fabs(q->lat - PLACE[i].lat) < 1e-6 && fabs(q->lon - PLACE[i].lon) < 1e-6)
            return PLACE[i].name;
    return "Custom location";
}

/* ------------------------------ running a search --------------------------- */
static void tree_shape(int *h, int *ideal)
{
    *h = kd_height(root);
    *ideal = 0;
    while ((1 << *ideal) < n_services + 1) (*ideal)++;
}

static int kd_size(const KDNode *n)
{
    return n ? 1 + kd_size(n->left) + kd_size(n->right) : 0;
}

/* Same calls as do_nearest() / do_range() in the terminal program.
   res must have room for n_services + MAXK hits.                             */
static int run_search(const Query *q, Hit *res)
{
    set_location(place_name(q), q->lat, q->lon);
    type_filter = q->type;
    visited = 0;
    if (q->radius_mode) {
        int cnt = range(root, my_x, my_y, q->r, 0, res, n_services, 0);
        qsort(res, (size_t)cnt, sizeof *res, cmp_hit);
        return cnt;
    }
    cur_k = q->k;
    nhits = 0;
    knn(root, my_x, my_y, 0);
    memcpy(res, hits, (size_t)nhits * sizeof *hits);
    return nhits;
}

/* ---------------------------------- SVG map -------------------------------- */
static double mp_cx, mp_cy, mp_k;                    /* map centre, km per unit */
#define PX(x) (MAP_PW / 2.0 + ((x) - mp_cx) / mp_k)
#define PY(y) (MAP_PH / 2.0 - ((y) - mp_cy) / mp_k)

static void map_fit(int include_you, double radius, const Hit *res, int nres, int zoom)
{                                                    /* same idea as draw_map() */
    if (zoom && include_you && (nres > 0 || radius > 0)) {      /* close-up on the answer */
        Bounds z = { my_x, my_x, my_y, my_y };
        if (radius > 0) {
            z.minx = my_x - radius; z.maxx = my_x + radius;
            z.miny = my_y - radius; z.maxy = my_y + radius;
        } else {
            for (int i = 0; i < nres; i++) {
                const Service *s = &res[i].node->svc;
                if (s->x < z.minx) z.minx = s->x;
                if (s->x > z.maxx) z.maxx = s->x;
                if (s->y < z.miny) z.miny = s->y;
                if (s->y > z.maxy) z.maxy = s->y;
            }
        }
        double zx = fmax((z.maxx - z.minx) * 1.5 + 1.2, 3.0);
        double zy = fmax((z.maxy - z.miny) * 1.5 + 1.2, 3.0);
        mp_cx = (z.minx + z.maxx) / 2;
        mp_cy = (z.miny + z.maxy) / 2;
        mp_k = fmax(zx / MAP_PW, zy / MAP_PH);
        return;
    }
    Bounds b = { my_x, my_x, my_y, my_y };
    if (!include_you) { b.minx = b.miny = 1e9; b.maxx = b.maxy = -1e9; }
    bounds_rec(root, &b);
    if (include_you && radius > 0) {
        if (my_x - radius < b.minx) b.minx = my_x - radius;
        if (my_x + radius > b.maxx) b.maxx = my_x + radius;
        if (my_y - radius < b.miny) b.miny = my_y - radius;
        if (my_y + radius > b.maxy) b.maxy = my_y + radius;
    }
    double rx = (b.maxx - b.minx) * 1.08 + 0.6;
    double ry = (b.maxy - b.miny) * 1.08 + 0.6;
    mp_cx = (b.minx + b.maxx) / 2;
    mp_cy = (b.miny + b.maxy) / 2;
    mp_k = fmax(rx / MAP_PW, ry / MAP_PH);
}

static double nice_floor(double target)              /* 0.5, 1, 2, 5, 10, 20 km */
{
    static const double S[] = { 0.5, 1, 2, 5, 10, 20 };
    double best = S[0];
    for (int i = 0; i < 6; i++) if (S[i] <= target) best = S[i];
    return best;
}

/* The lines that the KD-tree draws: a vertical line for every longitude split
   (even depth), a horizontal line for every latitude split (odd depth).
   Each line only spans the rectangle that its parent left for it.            */
static void svg_splits(Buf *b, const KDNode *n, int depth, int maxd,
                       double x0, double x1, double y0, double y1)
{
    if (!n || depth >= maxd) return;
    if (depth % 2 == 0) {
        double x = n->svc.x;
        bf(b, "<line class=\"split level x d%d\" x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\"/>\n",
           depth, PX(x), PY(y1), PX(x), PY(y0));
        svg_splits(b, n->left,  depth + 1, maxd, x0, x,  y0, y1);
        svg_splits(b, n->right, depth + 1, maxd, x,  x1, y0, y1);
    } else {
        double y = n->svc.y;
        bf(b, "<line class=\"split level y d%d\" x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\"/>\n",
           depth, PX(x0), PY(y), PX(x1), PY(y));
        svg_splits(b, n->left,  depth + 1, maxd, x0, x1, y0, y);
        svg_splits(b, n->right, depth + 1, maxd, x0, x1, y,  y1);
    }
}

static void link_open(Buf *b, int on, double lat, double lon, const char *suffix)
{
    if (on)
        bf(b, "<a href=\"/?lat=%.4f&amp;lon=%.4f%s\" tabindex=\"-1\">",
           clampd(lat, LAT_MIN, LAT_MAX), clampd(lon, LON_MIN, LON_MAX), suffix);
}
static void link_close(Buf *b, int on) { if (on) bput(b, "</a>"); }

/* Hospital pins inspect the current query, never navigate to a new origin.
   Compute the distance even for hospitals outside the ranked result set. */
static void marker_open(Buf *b, const Service *s, const char *kind, int interactive, const char *suffix)
{
    int inspect = interactive && s->type == HOSPITAL;
    link_open(b, interactive && !inspect, s->lat, s->lon, suffix);
    bf(b, "<g class=\"%s t%d\"", kind, (int)s->type);
    if (inspect) {
        double km = sqrt(dist2(my_x, my_y, s->x, s->y));
        bput(b, " role=\"button\" tabindex=\"0\" data-hospital=\"");
        besc(b, s->name);
        bf(b, "\" data-distance=\"%.2f km\" aria-label=\"", km);
        besc(b, s->name);
        bf(b, ", %.2f km from your location\"", km);
    }
    bput(b, "><title>");
}

static void svg_pins(Buf *b, const KDNode *n, int link, const char *suffix, int hospitals)
{
    if (!n) return;
    const Service *s = &n->svc;
    if ((s->type == HOSPITAL) == hospitals) {
        marker_open(b, s, "pin", link, suffix);
        besc(b, s->name);
        bf(b, " (%s)</title><circle cx=\"%.1f\" cy=\"%.1f\" r=\"%d\"/>"
              "<text x=\"%.1f\" y=\"%.1f\">%c</text></g>", TYPE_NAME[s->type],
           PX(s->x), PY(s->y), hospitals ? 13 : 7, PX(s->x), PY(s->y) + (hospitals ? 5 : 3.2), TYPE_SYM[s->type]);
        link_close(b, link && !hospitals);
        bput(b, "\n");
    }
    svg_pins(b, n->left, link, suffix, hospitals);
    svg_pins(b, n->right, link, suffix, hospitals);
}

#include "city_map.h"

/* interactive = the grid of clickable cells and pins that start a new search
   show_you    = draw the user's marker and (in radius mode) the search circle */
static void svg_map(Buf *b, const Query *q, const Hit *res, int nres,
                    int interactive, int show_you, int splits)
{
    double radius = (show_you && q->radius_mode) ? q->r : 0;
    char suffix[160];
    query_suffix(q, suffix, sizeof suffix, "&amp;");
    map_fit(show_you, radius, res, nres, q->zoom);

    double sx = MAP_PW * mp_k, sy = MAP_PH * mp_k;
    double xmin = mp_cx - sx / 2, xmax = mp_cx + sx / 2;
    double ymin = mp_cy - sy / 2, ymax = mp_cy + sy / 2;
    double step = nice_floor(sx / 6);

    bf(b, "<svg class=\"map\" viewBox=\"0 0 %d %d\" role=\"group\" "
          "aria-label=\"Schematic Bengaluru map with emergency services, not for navigation\">\n", MAP_PW, MAP_PH);
    bf(b, "<rect class=\"bg\" width=\"%d\" height=\"%d\"/>\n", MAP_PW, MAP_PH);
    city_map(b);

    bput(b, "<g class=\"grid\">");
    for (long i = (long)ceil(xmin / step); i * step <= xmax; i++)
        bf(b, "<line x1=\"%.1f\" y1=\"0\" x2=\"%.1f\" y2=\"%d\"/>", PX(i * step), PX(i * step), MAP_PH);
    for (long i = (long)ceil(ymin / step); i * step <= ymax; i++)
        bf(b, "<line x1=\"0\" y1=\"%.1f\" x2=\"%d\" y2=\"%.1f\"/>", PY(i * step), MAP_PW, PY(i * step));
    bput(b, "</g>\n");

    if (splits > 0) {
        bput(b, "<g class=\"splits\">\n");
        svg_splits(b, root, 0, splits, xmin, xmax, ymin, ymax);
        bput(b, "</g>\n");
    }
    if (radius > 0)
        bf(b, "<circle class=\"radius\" cx=\"%.1f\" cy=\"%.1f\" r=\"%.1f\"/>\n",
           PX(my_x), PY(my_y), radius / mp_k);

    if (show_you) {
        for (int i = 0; i < nres; ++i)
            bf(b, "<line class=\"connection\" x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\"/>",
               PX(my_x), PY(my_y), PX(res[i].node->svc.x), PY(res[i].node->svc.y));
    }

    if (interactive) {                       /* invisible cells: click = new location */
        double cw = (double)MAP_PW / CELLS_X, ch = (double)MAP_PH / CELLS_Y;
        bput(b, "<g class=\"cells\" aria-hidden=\"true\">\n");
        for (int j = 0; j < CELLS_Y; j++)
            for (int i = 0; i < CELLS_X; i++) {
                double x = mp_cx + ((i + 0.5) * cw - MAP_PW / 2.0) * mp_k;
                double y = mp_cy - ((j + 0.5) * ch - MAP_PH / 2.0) * mp_k;
                link_open(b, 1, LAT0 + y / KM_PER_DEG_LAT, LON0 + x / km_per_deg_lon, suffix);
                bf(b, "<rect class=\"cell\" x=\"%.2f\" y=\"%.2f\" width=\"%.2f\" height=\"%.2f\"/></a>",
                   i * cw, j * ch, cw, ch);
            }
        bput(b, "\n</g>\n");
    }

    bput(b, "<g class=\"pins\">\n");
    svg_pins(b, root, interactive, suffix, 0);
    svg_pins(b, root, interactive, suffix, 1);
    bput(b, "</g>\n<g class=\"hits\">\n");
    for (int i = nres - 1; i >= 0; i--) {            /* best result drawn last = on top */
        const Service *s = &res[i].node->svc;
        marker_open(b, s, "hit", interactive, suffix);
        bf(b, "#%d ", i + 1);
        besc(b, s->name);
        bf(b, "</title><circle class=\"halo\" cx=\"%.1f\" cy=\"%.1f\" r=\"%d\"/>"
              "<circle cx=\"%.1f\" cy=\"%.1f\" r=\"%g\"/><text x=\"%.1f\" y=\"%.1f\">%d</text></g>",
           PX(s->x), PY(s->y), s->type == HOSPITAL ? 21 : 16,
           PX(s->x), PY(s->y), s->type == HOSPITAL ? 15.0 : 10.5, PX(s->x), PY(s->y) + 4.2, i + 1);
        link_close(b, interactive && s->type != HOSPITAL);
        bput(b, "\n");
    }
    bput(b, "</g>\n");

    /* Emit result anchors in rank order. The browser measures the actual
       glyphs after zoom or resize, so long and UTF-8 names get enough room. */
    for (int i = 0; i < nres; ++i) {
        const Service *s = &res[i].node->svc;
        bf(b, "<text class=\"lbl service-label\" x=\"%.1f\" y=\"%.1f\">",
           PX(s->x), PY(s->y));
        besc(b, s->name);
        bput(b, "</text>\n");
    }

    if (show_you) {
        double px = PX(my_x), py = PY(my_y);
        bf(b, "<g class=\"you\"><title>You are here: ");
        besc(b, my_place);
        bf(b, "</title><circle class=\"ring\" cx=\"%.1f\" cy=\"%.1f\" r=\"13\"/>"
              "<circle cx=\"%.1f\" cy=\"%.1f\" r=\"5\"/>"
              "<path d=\"M%.1f %.1fh-19M%.1f %.1fh19M%.1f %.1fv-19M%.1f %.1fv19\"/></g>\n",
           px, py, px, py, px - 6, py, px + 6, py, px, py - 6, px, py + 6);
        bf(b, "<text class=\"lbl you-lbl\" x=\"%.1f\" y=\"%.1f\">You</text>\n", px, py);
    }

    double bar = step / mp_k;                        /* scale bar = one grid square */
    bf(b, "<g class=\"deco\"><path d=\"M18 %d v-7 h%.1f v7\"/><text x=\"18\" y=\"%d\">%g km</text>"
          "<path class=\"north\" d=\"M%d 20 l7 18 h-14z\"/><text class=\"nt\" x=\"%d\" y=\"58\">N</text></g>\n",
       MAP_PH - 14, bar, MAP_PH - 24, step, MAP_PW - 24, MAP_PW - 24);
    bput(b, "</svg>\n");
    if (splits > 0) {
        int shown = kd_height(root);
        if (shown > splits) shown = splits;
        bput(b, "<ul class=\"legend split-legend\" aria-label=\"KD-tree split levels\">");
        for (int d = 0; d < shown; ++d)
            bf(b, "<li><i class=\"ln level d%d\" aria-hidden=\"true\"></i>Level %d%s</li>",
               d, d + 1, d == 0 ? " (root)" : "");
        bput(b, "</ul><p class=\"split-help\">Color = tree level &middot; Vertical = longitude &middot; Horizontal = latitude. Root is level 1 (depth 0); thicker lines are closer to the root.</p>\n");
    }
}

/* --------------------------- page building blocks -------------------------- */
static void badge(Buf *b, int type)
{
    bf(b, "<span class=\"badge t%d\">%s</span>", type, TYPE_NAME[type]);
}

static void type_options(Buf *b, int sel, int with_any)
{
    if (with_any) bf(b, "<option value=\"any\"%s>Any type</option>", sel < 0 ? " selected" : "");
    for (int t = 0; t < NTYPES; t++)
        bf(b, "<option value=\"%s\"%s>%s</option>", SLUG[t], sel == t ? " selected" : "", TYPE_NAME[t]);
}

static void html_head(Buf *b, const char *title, int active)
{
    int h, ideal;
    tree_shape(&h, &ideal);
    bput(b, "<!doctype html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n"
            "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n<title>");
    besc(b, title);
    bput(b, " &middot; ResQ-Locator</title>\n"
            "<link rel=\"icon\" href=\"data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' "
            "viewBox='0 0 32 32'%3E%3Crect width='32' height='32' rx='7' fill='%232563eb'/%3E%3Cpath "
            "d='M13 7h6v6h6v6h-6v6h-6v-6H7v-6h6z' fill='white'/%3E%3C/svg%3E\">\n"
            "<link rel=\"stylesheet\" href=\"/style.css\">\n<script defer src=\"/map.js\"></script>\n</head>\n<body>\n"
            "<header class=\"top\"><div class=\"wrap topbar\">\n"
            "<a class=\"brand\" href=\"/\"><span class=\"logo\" aria-hidden=\"true\"></span>"
            "<span><strong>ResQ<span class=\"brand-separator\"> / </span>LOCATOR</strong><small>EMERGENCY SERVICES NETWORK</small></span></a>\n"
            "<nav aria-label=\"Main\">");
    bf(b, "<a href=\"/\"%s>Find services</a>", active == 0 ? " class=\"on\" aria-current=\"page\"" : "");
    bf(b, "<a href=\"/tree\"%s>KD-tree explorer</a>", active == 1 ? " class=\"on\" aria-current=\"page\"" : "");
    bf(b, "<a href=\"/speed\"%s>Algorithm analysis</a></nav>\n", active == 2 ? " class=\"on\" aria-current=\"page\"" : "");
    bf(b, "<p class=\"stats\"><span>%d services</span><span>tree height %d / ideal %d</span></p>\n",
       n_services, h, ideal);
    bput(b, "</div></header>\n<main class=\"wrap\">\n<h1 class=\"sr-only\">");
    besc(b, title);
    bput(b, "</h1>\n");
    bput(b, "<div class=\"page-intro\"><div><p class=\"eyebrow\">BENGALURU &nbsp; / &nbsp; RESPONSE INTELLIGENCE</p>");
    bf(b, "<p class=\"page-title\">%s</p><p class=\"intro-copy\">%s</p></div><span class=\"system-status\"><i></i> Local C engine online</span></div>",
       active == 0 ? "Every second. Every connection." : active == 1 ? "Inside the search." : "Performance, measured.",
       active == 0 ? "Find nearby emergency services with the power of a KD-tree." : active == 1 ? "Explore the spatial structure behind every result." : "Compare spatial search against brute force using real measurements.");
}

static void html_foot(Buf *b)
{
    bput(b, "</main>\n<footer class=\"wrap\"><p>Demo data with approximate coordinates. "
            "In a real emergency, dial <strong>112</strong>.</p>"
            "<p>Service search powered by a 2-D KD-tree in C</p>"
            "</footer>\n</body>\n</html>\n");
}

static void html_errors(Buf *b, const Buf *errs)
{
    if (errs && errs->len)
        bf(b, "<div class=\"note bad\" role=\"alert\"><strong>Please check:</strong><ul>%s</ul></div>\n", errs->p);
}

typedef struct { char name[64], type[32], lat[32], lon[32]; int open; } ServiceAddForm;

static void html_results(Buf *b, const Hit *res, int nres)
{
    if (nres == 0) { bput(b, "<p class=\"empty\">No matching service found.</p>\n"); return; }
    bput(b, "<div class=\"tablewrap\"><table class=\"tbl\"><thead><tr><th>#</th><th>Service</th>"
            "<th>Type</th><th class=\"num\">Distance</th><th>Direction</th></tr></thead>\n<tbody>\n");
    for (int i = 0; i < nres; i++) {
        const Service *s = &res[i].node->svc;
        bf(b, "<tr><td class=\"rank\">%d</td><td>", i + 1);
        besc(b, s->name);
        bput(b, "</td><td>");
        badge(b, s->type);
        bf(b, "</td><td class=\"num\">%.2f km</td><td>%s</td></tr>\n", sqrt(res[i].d2),
           compass(s->x - my_x, s->y - my_y));
    }
    bput(b, "</tbody></table></div>\n");
}

/* --------------------------------- home page -------------------------------- */
static void page_home(Buf *b, const Query *q, const Buf *errs, const char *qs, const ServiceAddForm *af)
{
    Hit *res = xmalloc((size_t)(n_services + MAXK) * sizeof *res);
    int nres = run_search(q, res);
    int vis = visited;
    char suffix[160], v[16];
    query_suffix(q, suffix, sizeof suffix, "&amp;");

    html_head(b, "Search", 0);
    {
        int counts[NTYPES] = {0};
        kd_count_types(root, counts);
        bput(b, "<div class=\"overview\" aria-label=\"Service counts\">");
        for (int t = 0; t < NTYPES; ++t)
            bf(b, "<div class=\"metric\"><span class=\"metric-symbol t%d\">%c</span><div><span class=\"metric-label\">%s</span><strong>%02d</strong></div><span class=\"metric-caption\">IN NETWORK</span></div>", t, TYPE_SYM[t], TYPE_NAME[t], counts[t]);
        bput(b, "</div>");
    }

    if (qs && param(qs, "notice", v, sizeof v) && !strcmp(v, "added")) {
        char d[16] = "0", sv[16] = "0";
        param(qs, "depth", d, sizeof d);
        param(qs, "saved", sv, sizeof sv);
        int depth = 0;
        parse_int(d, 0, INT_MAX, &depth);
        bf(b, "<div class=\"note good\" role=\"status\">Service inserted into the KD-tree at depth %d. %s</div>\n",
           depth < 0 ? 0 : depth, sv[0] == '1' ? "Saved to " DATAFILE "."
           : "Could not write " DATAFILE " - the change is kept until the server stops.");
    }
    html_errors(b, errs);

    bput(b, "<div class=\"layout\">\n<aside class=\"rail\">\n");

    /* ---- search form ---- */
    bput(b, "<form class=\"card search\" method=\"get\" action=\"/\">\n<h2><span class=\"step\">1</span> Your location</h2>\n<p class=\"chips\">");
    for (int i = 0; i < N_PLACE; i++) {
        int on = fabs(q->lat - PLACE[i].lat) < 1e-6 && fabs(q->lon - PLACE[i].lon) < 1e-6;
        bf(b, "<a class=\"chip%s\" href=\"/?lat=%.4f&amp;lon=%.4f%s\">%s</a>", on ? " on" : "",
           PLACE[i].lat, PLACE[i].lon, suffix, PLACE[i].name);
    }
    bf(b, "</p>\n<div class=\"pair\"><label>Latitude<input type=\"number\" name=\"lat\" step=\"any\" "
          "min=\"12.6\" max=\"13.3\" value=\"%.4f\" required></label>"
          "<label>Longitude<input type=\"number\" name=\"lon\" step=\"any\" min=\"77.3\" max=\"77.9\" "
          "value=\"%.4f\" required></label></div>\n"
          "<p class=\"hint\">Or click anywhere on the map.</p>\n", q->lat, q->lon);

    bput(b, "<h2><span class=\"step\">2</span> What to find</h2>\n");
    bf(b, "<input class=\"sr\" type=\"radio\" name=\"mode\" id=\"m-n\" value=\"nearest\"%s>"
          "<input class=\"sr\" type=\"radio\" name=\"mode\" id=\"m-r\" value=\"radius\"%s>\n",
       q->radius_mode ? "" : " checked", q->radius_mode ? " checked" : "");
    bput(b, "<div class=\"seg\"><label for=\"m-n\">Nearest K</label><label for=\"m-r\">Within radius</label></div>\n"
            "<label>Service type<select name=\"type\">");
    type_options(b, q->type, 1);
    bf(b, "</select></label>\n"
          "<label class=\"f-k\">How many results? (1 to 5)<input type=\"number\" name=\"k\" min=\"1\" max=\"5\" value=\"%d\"></label>\n"
          "<label class=\"f-r\">Radius in km (0.5 to 20)<input type=\"number\" name=\"r\" min=\"0.5\" max=\"20\" "
          "step=\"any\" value=\"%g\"></label>\n", q->k, q->r);
    bput(b, "<label>Draw KD-tree split lines<select name=\"splits\">");
    for (int s = 0; s <= MAX_SPLITS; s++) {
        if (s == 0) bf(b, "<option value=\"0\"%s>Off</option>", q->splits == 0 ? " selected" : "");
        else bf(b, "<option value=\"%d\"%s>%d level%s</option>", s, q->splits == s ? " selected" : "", s, s > 1 ? "s" : "");
    }
    bf(b, "</select></label>\n<input type=\"hidden\" name=\"zoom\" value=\"%d\">\n"
          "<button class=\"btn\" type=\"submit\">Find services &rarr;</button>\n</form>\n", q->zoom);

    /* ---- add a service ---- */
    bf(b, "<details class=\"card add\"%s><summary>Add a new service <small>KD-tree insertion</small></summary>\n"
          "<form method=\"post\" action=\"/add\">\n", af->open ? " open" : "");
    bf(b, "<input type=\"hidden\" name=\"lat\" value=\"%.4f\"><input type=\"hidden\" name=\"lon\" value=\"%.4f\">"
          "<input type=\"hidden\" name=\"mode\" value=\"%s\"><input type=\"hidden\" name=\"type\" value=\"%s\">"
          "<input type=\"hidden\" name=\"k\" value=\"%d\"><input type=\"hidden\" name=\"r\" value=\"%g\">"
          "<input type=\"hidden\" name=\"splits\" value=\"%d\"><input type=\"hidden\" name=\"zoom\" value=\"%d\">\n",
       q->lat, q->lon, q->radius_mode ? "radius" : "nearest", q->type < 0 ? "any" : SLUG[q->type],
       q->k, q->r, q->splits, q->zoom);
    bput(b, "<label>Name<input type=\"text\" name=\"sname\" maxlength=\"47\" required value=\"");
    besc(b, af->name);
    int st = type_from_text(af->type);
    bput(b, "\"></label>\n<label>Type<select name=\"stype\">");
    type_options(b, st < 0 ? 0 : st, 0);
    bput(b, "</select></label>\n<div class=\"pair\"><label>Latitude<input type=\"number\" name=\"slat\" step=\"any\" "
            "min=\"12.6\" max=\"13.3\" required value=\"");
    besc(b, af->lat);
    bput(b, "\"></label><label>Longitude<input type=\"number\" name=\"slon\" step=\"any\" min=\"77.3\" max=\"77.9\" "
            "required value=\"");
    besc(b, af->lon);
    bput(b, "\"></label></div>\n<button class=\"btn alt\" type=\"submit\">Insert into the tree</button>\n"
            "</form>\n</details>\n");

    bput(b, "<div class=\"card tools\"><a href=\"/tree\">View the KD-tree structure<span>&rarr;</span></a>"
            "<a href=\"/speed\">Speed test vs brute force<span>&rarr;</span></a></div>\n");
    bput(b, "</aside>\n<div class=\"main\">\n");

    /* ---- result summary ---- */
    const char *what = q->type < 0 ? "services" : TYPE_NAME[q->type];
    bput(b, "<section class=\"card result\">\n<div class=\"result-head\"><h2>");
    if (q->radius_mode) bf(b, "%s within %g km of ", q->type < 0 ? "All services" : TYPE_NAME[q->type], q->r);
    else bf(b, "Nearest %d %s to ", q->k, what);
    besc(b, my_place);
    bf(b, "</h2><span class=\"coord\">%.4f N, %.4f E</span></div>\n", q->lat, q->lon);
    bf(b, "<div class=\"prune\"><div class=\"bar\" aria-hidden=\"true\"><i style=\"width:%.1f%%\"></i></div>"
          "<p>The KD-tree examined <strong>%d</strong> of <strong>%d</strong> nodes. "
          "Brute force would check all <strong>%d</strong>.</p></div>\n",
       100.0 * vis / n_services, vis, n_services, n_services);
    html_results(b, res, nres);
    bput(b, "</section>\n");

    /* ---- map ---- */
    int cnt[NTYPES] = { 0 };
    kd_count_types(root, cnt);
    bput(b, "<section class=\"card mapcard\">\n");
    if (nres > 0 || q->radius_mode) {
        Query zq = *q;
        char zs[160];
        zq.zoom = !q->zoom;
        query_suffix(&zq, zs, sizeof zs, "&amp;");
        bf(b, "<div class=\"map-head\"><div><p class=\"eyebrow\">CITY OVERVIEW</p><h2>Bengaluru <span class=\"map-tag\">BLR</span></h2></div><a class=\"pill\" href=\"/?lat=%.4f&amp;lon=%.4f%s\">%s</a></div>\n",
           q->lat, q->lon, zs, q->zoom ? "Show the whole city" : "Zoom to the results");
    }
    svg_map(b, q, res, nres, 1, 1, q->splits);
    bput(b, "<div class=\"map-caption\"><span>SCHEMATIC MAP &middot; Approximate Bengaluru representation</span><span>Click to set location</span></div><p class=\"map-disclaimer\">Illustrative streets, not Google Maps data. Black connections show straight-line proximity, not driving routes.</p>");
    bput(b, "<ul class=\"legend\">");
    for (int t = 0; t < NTYPES; t++)
        bf(b, "<li><i class=\"dot t%d\"></i>%s <small>%d</small></li>", t, TYPE_NAME[t], cnt[t]);
    bput(b, "<li><i class=\"dot you\"></i>You</li><li><i class=\"dot hit\"></i>Result (numbered)</li>");
    if (q->radius_mode) bput(b, "<li><i class=\"dot rad\"></i>Search radius</li>");
    bput(b, "</ul>\n</section>\n</div>\n</div>\n");
    html_foot(b);
    free(res);
}

/* --------------------------------- tree page -------------------------------- */
static void html_tree_node(Buf *b, const KDNode *n, int depth, int maxdepth, const char *side)
{
    if (!n) return;
    if (depth >= maxdepth) {
        bf(b, "<li class=\"more\">%s<span>&hellip; %d more node%s below</span></li>\n",
           side, kd_size(n), kd_size(n) == 1 ? "" : "s");
        return;
    }
    int axis = depth % 2;
    bput(b, "<li>");
    if (n->left || n->right) bf(b, "<details%s><summary>", depth < 3 ? " open" : "");
    else bput(b, "<div class=\"leaf\">");
    bput(b, side);
    bf(b, "<span class=\"axis %c\">%c</span> %s %.4f &middot; <strong>", axis ? 'y' : 'x',
       axis ? 'Y' : 'X', axis ? "lat" : "lon", axis ? n->svc.lat : n->svc.lon);
    besc(b, n->svc.name);
    bput(b, "</strong> ");
    badge(b, n->svc.type);
    if (n->left || n->right) {
        bput(b, "</summary>\n<ul>\n");
        html_tree_node(b, n->left,  depth + 1, maxdepth, "<span class=\"side\">&le;</span>");
        html_tree_node(b, n->right, depth + 1, maxdepth, "<span class=\"side\">&ge;</span>");
        bput(b, "</ul>\n</details>");
    } else bput(b, "</div>");
    bput(b, "</li>\n");
}

static void rebuild_tree(void)                       /* same as do_view_tree() */
{
    Service *all = xmalloc((size_t)n_services * sizeof *all);
    int n = kd_collect(root, all, 0);
    kd_free(root);
    root = kd_build(all, 0, n, 0);
    free(all);
}

static void page_tree(Buf *b, const char *qs)
{
    char v[32];
    int levels = 4, h, ideal;
    if (param(qs, "levels", v, sizeof v) && !parse_int(v, 1, 12, &levels)) levels = 4;
    tree_shape(&h, &ideal);

    html_head(b, "KD-tree", 1);
    if (param(qs, "notice", v, sizeof v) && !strcmp(v, "rebuilt"))
        bf(b, "<div class=\"note good\" role=\"status\">Tree rebuilt from the median. New height = %d.</div>\n", h);

    bput(b, "<div class=\"layout\">\n<aside class=\"rail\">\n<section class=\"card\">\n<h2>Tree statistics</h2>\n");
    bf(b, "<dl class=\"facts\"><div><dt>Nodes</dt><dd>%d</dd></div><div><dt>Height</dt><dd>%d</dd></div>"
          "<div><dt>Ideal height</dt><dd>%d</dd></div><div><dt>Balanced</dt><dd>%s</dd></div></dl>\n",
       n_services, h, ideal, h <= ideal ? "yes" : "no");
    if (h > ideal)
        bf(b, "<p class=\"hint\">Inserts made the tree taller than needed. Rebuilding picks the median again at every level.</p>\n"
              "<form method=\"post\" action=\"/rebuild\"><input type=\"hidden\" name=\"levels\" value=\"%d\">"
              "<button class=\"btn\" type=\"submit\">Rebuild balanced tree</button></form>\n", levels);
    else bput(b, "<p class=\"hint\">The tree is as short as it can be, so a search needs about log<sub>2</sub>(n) steps.</p>\n");
    bf(b, "</section>\n<form class=\"card\" method=\"get\" action=\"/tree\"><h2>Levels to display</h2>"
          "<label>1 to 12<input type=\"number\" name=\"levels\" min=\"1\" max=\"12\" value=\"%d\"></label>"
          "<button class=\"btn alt\" type=\"submit\">Show</button></form>\n", levels);
    bput(b, "<div class=\"card howto\"><h2>How to read it</h2><ul>"
            "<li><span class=\"axis x\">X</span> even levels split on <strong>longitude</strong> (vertical line).</li>"
            "<li><span class=\"axis y\">Y</span> odd levels split on <strong>latitude</strong> (horizontal line).</li>"
            "<li><span class=\"side\">&le;</span> left child: smaller or equal to the split value.</li>"
            "<li><span class=\"side\">&ge;</span> right child: equal or larger.</li></ul></div>\n"
            "</aside>\n<div class=\"main\">\n");

    bf(b, "<section class=\"card\"><h2>KD-tree, first %d level%s</h2>\n<ul class=\"tree\">\n", levels, levels > 1 ? "s" : "");
    html_tree_node(b, root, 0, levels, "");
    bput(b, "</ul>\n</section>\n");

    Query q;
    query_defaults(&q);
    bf(b, "<section class=\"card mapcard\"><h2>How the first %d level%s cut the map</h2>\n",
       levels < MAX_SPLITS ? levels : MAX_SPLITS, (levels < MAX_SPLITS ? levels : MAX_SPLITS) > 1 ? "s" : "");
    svg_map(b, &q, NULL, 0, 0, 0, levels < MAX_SPLITS ? levels : MAX_SPLITS);
    bput(b, "</section>\n</div>\n</div>\n");
    html_foot(b);
}

/* --------------------------------- speed test ------------------------------- */
static double r01(void) { return (double)rand() / ((double)RAND_MAX + 1.0); }

typedef struct { int n, q, height, mismatch; double kd_nodes, kd_ms, bf_ms; } Speed;

static const char *commas(int v, char *out)          /* 10000 -> 10,000 */
{
    char t[24];
    int n = snprintf(t, sizeof t, "%d", v), o = 0;
    for (int i = 0; i < n; i++) {
        if (i > 0 && (n - i) % 3 == 0) out[o++] = ',';
        out[o++] = t[i];
    }
    out[o] = '\0';
    return out;
}

/* Same experiment as do_speedtest() in the terminal program.                  */
static void run_speedtest(Speed *sp)
{
    const int N = 10000, Q = 2000;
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
    sp->kd_ms = 1000.0 * (double)(clock() - t0) / CLOCKS_PER_SEC;

    t0 = clock();
    for (int q = 0; q < Q; q++) {
        double best = 1e300;
        for (int i = 0; i < N; i++) {
            double d = dist2(qx[q], qy[q], pts[i].x, pts[i].y);
            if (d < best) best = d;
        }
        bf_d[q] = best;
    }
    sp->bf_ms = 1000.0 * (double)(clock() - t0) / CLOCKS_PER_SEC;

    sp->mismatch = 0;
    for (int q = 0; q < Q; q++) if (fabs(kd_d[q] - bf_d[q]) > 1e-9) sp->mismatch++;
    sp->n = N;
    sp->q = Q;
    sp->height = kd_height(tree);
    sp->kd_nodes = (double)total_visited / Q;

    type_filter = saved_filter;
    cur_k = saved_k;
    kd_free(tree);
    free(pts); free(qx); free(qy); free(kd_d); free(bf_d);
}

static void page_speed(Buf *b)
{
    Speed s;
    char cn[24], cq[24];
    run_speedtest(&s);
    html_head(b, "Speed test", 2);
    bf(b, "<section class=\"card wide\">\n<h2>KD-tree vs brute force</h2>\n"
          "<p class=\"lead\">A KD-tree of <strong>%s random services</strong> answers <strong>%s random "
          "nearest-service queries</strong>. Then the same queries are repeated by checking every service.</p>\n",
       commas(s.n, cn), commas(s.q, cq));
    bf(b, "<div class=\"race\"><div class=\"lane\"><span>KD-tree</span><div class=\"bar\"><i style=\"width:%.2f%%\"></i></div>"
          "<b>%.1f nodes per query</b></div>"
          "<div class=\"lane\"><span>Brute force</span><div class=\"bar slow\"><i style=\"width:100%%\"></i></div>"
          "<b>%s nodes per query</b></div></div>\n",
       fmax(100.0 * s.kd_nodes / s.n, 0.4), s.kd_nodes, commas(s.n, cn));
    bf(b, "<dl class=\"facts big\"><div><dt>Nodes checked</dt><dd>about %.0f&times; fewer</dd></div>"
          "<div><dt>KD-tree height</dt><dd>%d</dd></div>"
          "<div><dt>Queries where answers differ</dt><dd>%d</dd></div></dl>\n", (double)s.n / s.kd_nodes, s.height, s.mismatch);
    bf(b, "<table class=\"tbl\"><thead><tr><th></th><th class=\"num\">KD-tree</th><th class=\"num\">Brute force</th></tr></thead><tbody>"
          "<tr><td>Nodes per query</td><td class=\"num\">%.1f</td><td class=\"num\">%s</td></tr>"
          "<tr><td>Total time for %s queries</td><td class=\"num\">%.1f ms</td><td class=\"num\">%.1f ms</td></tr>"
          "</tbody></table>\n", s.kd_nodes, commas(s.n, cn), commas(s.q, cq), s.kd_ms, s.bf_ms);
    bput(b, "<p class=\"hint\">0 differing answers means the KD-tree is exactly as correct as checking everything. "
            "Times and generated point sets can vary between platforms; both methods use the same points and queries.</p>\n"
            "<p><a class=\"btn alt\" href=\"/speed\">Run again</a></p>\n</section>\n");
    html_foot(b);
}

/* ------------------------------- adding services ---------------------------- */
static void field(const char *body, const char *key, char *out, size_t n)
{
    if (!param(body, key, out, n)) out[0] = '\0';
}

static void sanitize_name(const char *src, char *dst, size_t n)
{
    if (!n) return;
    while (*src && (isspace((unsigned char)*src) || *src == ',' || (unsigned char)*src == 127)) src++;
    size_t len = strlen(src);
    while (len > 0 && src[len - 1] == ' ') len--;
    if (len > n - 1) {
        len = n - 1;
        while (len > 0 && ((unsigned char)src[len] & 0xC0) == 0x80) len--;   /* keep UTF-8 whole */
    }
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)src[i];
        dst[i] = (c < 32 || c == 127 || c == ',') ? ' ' : (char)c;           /* CSV-safe, like the terminal */
    }
    while (len > 0 && dst[len - 1] == ' ') len--;
    dst[len] = '\0';
}

/* ------------------------------- HTTP plumbing ------------------------------ */
#ifndef __EMSCRIPTEN__
static int g_port = PORT_DEFAULT;

static int send_all(sock_t c, const char *p, size_t n)
{
    while (n > 0) {
        int w = (int)send(c, p, (int)(n > 65536 ? 65536 : n), 0);
        if (w <= 0) return 0;
        p += w;
        n -= (size_t)w;
    }
    return 1;
}

static void respond(sock_t c, int status, const char *reason, const char *ctype,
                    const char *body, size_t len, const char *extra)
{
    char head[1024];
    int hl = snprintf(head, sizeof head,
        "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %lu\r\nCache-Control: no-store\r\n"
        "X-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\n"
        "Content-Security-Policy: default-src 'self'; img-src 'self' data:; style-src 'self' 'unsafe-inline'; "
        "form-action 'self'; frame-ancestors 'none'\r\n%sConnection: close\r\n\r\n",
        status, reason, ctype, (unsigned long)len, extra ? extra : "");
    if (hl > 0 && (size_t)hl < sizeof head && send_all(c, head, (size_t)hl) && len)
        send_all(c, body, len);
}

static void respond_html(sock_t c, int status, const char *reason, Buf *page)
{
    respond(c, status, reason, "text/html; charset=utf-8", page->p ? page->p : "", page->len, NULL);
}

static void respond_error(sock_t c, int status, const char *reason, const char *msg)
{
    Buf b = { 0 };
    html_head(&b, reason, -1);
    bf(&b, "<section class=\"card wide\"><h2>%d %s</h2><p>%s</p><p><a class=\"btn alt\" href=\"/\">Back to the search page</a></p></section>\n",
       status, reason, msg);
    html_foot(&b);
    respond_html(c, status, reason, &b);
    free(b.p);
}

static void redirect(sock_t c, const char *where)
{
    char extra[400];
    snprintf(extra, sizeof extra, "Location: %s\r\n", where);
    respond(c, 303, "See Other", "text/plain; charset=utf-8", "", 0, extra);
}

static int ieq_n(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        if (!*a) return 1;
    }
    return 1;
}

static int header_value(const char *req, const char *name, char *out, size_t n)
{
    size_t nl = strlen(name);
    int found = 0;
    const char *p = strstr(req, "\r\n");
    while (p) {
        p += 2;
        if (p[0] == '\r' || p[0] == '\0') break;                 /* blank line = end of headers */
        if (ieq_n(p, name, nl) && p[nl] == ':') {
            p += nl + 1;
            while (*p == ' ' || *p == '\t') p++;
            size_t len = strcspn(p, "\r\n");
            while (len && (p[len - 1] == ' ' || p[len - 1] == '\t')) len--;
            if (found || len >= n) {
                if (n) out[0] = '\0';
                return -1;
            }
            memcpy(out, p, len);
            out[len] = '\0';
            found = 1;
        }
        p = strstr(p, "\r\n");
    }
    return found;
}

/* HTTP lengths contain decimal digits only, with no sign or suffix. */
static int content_length(const char *text, long *out)
{
    if (!*text) return 0;
    long value = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        if (*p < '0' || *p > '9') return 0;
        if (value > (LONG_MAX - (*p - '0')) / 10) return 0;
        value = value * 10 + (*p - '0');
    }
    *out = value;
    return 1;
}

/* Only pages opened on this computer may talk to the server. This stops other
   websites from submitting forms to it (CSRF) or reaching it by a fake name.   */
static int local_name(const char *host, int with_scheme)
{
    char ok[2][48];
    snprintf(ok[0], sizeof ok[0], "%slocalhost:%d", with_scheme ? "http://" : "", g_port);
    snprintf(ok[1], sizeof ok[1], "%s127.0.0.1:%d", with_scheme ? "http://" : "", g_port);
    return !strcmp(host, ok[0]) || !strcmp(host, ok[1]);
}

static int wait_readable(sock_t c, int seconds)
{
    fd_set fds;
    struct timeval tv;
    FD_ZERO(&fds);
    FD_SET(c, &fds);
    tv.tv_sec = seconds;
    tv.tv_usec = 0;
    return select((int)c + 1, &fds, NULL, NULL, &tv) > 0;
}

/* Only called with the two literal asset names below. */
static void serve_asset(sock_t c, const char *name, const char *mime)
{
    FILE *f = fopen(name, "rb");
    if (!f) { respond_error(c, 404, "Not Found", "Missing UI file."); return; }
    char *data = xmalloc(262144);
    size_t n = fread(data, 1, 262144, f);
    fclose(f);
    respond(c, 200, "OK", mime, data, n, NULL);
    free(data);
}

#endif

/* The socket and WebAssembly builds share request validation and rendering.
   A successful form submission returns a redirect to the updated view. */
static int add_service(const char *body, Buf *page, char where[300])
{
    Query q;
    Buf scratch = { 0 }, errs = { 0 };
    parse_query(body, &q, &scratch);                 /* the hidden fields: where the user was */
    free(scratch.p);

    ServiceAddForm af;
    memset(&af, 0, sizeof af);
    char raw[192], stype[24]; /* up to 47 four-byte UTF-8 characters */
    field(body, "sname", raw, sizeof raw);
    sanitize_name(raw, af.name, 48);
    field(body, "stype", stype, sizeof stype);
    snprintf(af.type, sizeof af.type, "%s", stype);
    field(body, "slat", af.lat, sizeof af.lat);
    field(body, "slon", af.lon, sizeof af.lon);
    af.open = 1;

    Service s;
    memset(&s, 0, sizeof s);
    if (af.name[0] == '\0') bput(&errs, "<li>Please enter a name for the new service.</li>");
    int t = type_from_text(stype);
    if (t < 0) bput(&errs, "<li>Please choose a service type.</li>");
    if (!parse_double(af.lat, LAT_MIN, LAT_MAX, &s.lat)) bput(&errs, "<li>Latitude must be a number from 12.6 to 13.3.</li>");
    if (!parse_double(af.lon, LON_MIN, LON_MAX, &s.lon)) bput(&errs, "<li>Longitude must be a number from 77.3 to 77.9.</li>");

    if (errs.len) {
        page_home(page, &q, &errs, NULL, &af);
        free(errs.p);
        return 400;
    }
    memcpy(s.name, af.name, sizeof s.name);
    s.type = (Type)t;
    project(&s);
    root = kd_insert(root, &s, 0);                   /* the KD-tree insertion */
    n_services++;
    int saved = save_file();

    char suffix[160];
    query_suffix(&q, suffix, sizeof suffix, "&");
    snprintf(where, 300, "/?lat=%.4f&lon=%.4f%s&notice=added&depth=%d&saved=%d",
             q.lat, q.lon, suffix, last_insert_depth, saved);
    free(errs.p);
    return 303;
}

static int render_page(int is_post, const char *target, const char *qs, const char *body,
                       Buf *page, char where[300])
{
    if (!is_post && !strcmp(target, "/")) {
        Query q;
        Buf errs = { 0 };
        ServiceAddForm af = { 0 };
        parse_query(qs, &q, &errs);
        snprintf(af.type, sizeof af.type, "hospital");
        snprintf(af.lat, sizeof af.lat, "%.4f", q.lat);
        snprintf(af.lon, sizeof af.lon, "%.4f", q.lon);
        page_home(page, &q, &errs, qs, &af);
        free(errs.p);
        return errs.len ? 400 : 200;
    }
    if (!is_post && !strcmp(target, "/tree")) {
        page_tree(page, qs);
    } else if (!is_post && !strcmp(target, "/speed")) {
        page_speed(page);
    } else if (is_post && !strcmp(target, "/add")) {
        return add_service(body, page, where);
    } else if (is_post && !strcmp(target, "/rebuild")) {
        char v[16];
        int levels = 4;
        if (param(body, "levels", v, sizeof v) && !parse_int(v, 1, 12, &levels)) levels = 4;
        rebuild_tree();
        snprintf(where, 300, "/tree?levels=%d&notice=rebuilt", levels);
        return 303;
    } else {
        return 404;
    }
    return 200;
}

#ifdef __EMSCRIPTEN__
/* Browser adapter. The virtual CSV is restored before the first request.
   The returned page stays valid until the next call. */
EMSCRIPTEN_KEEPALIVE
const char *resq_page(int post, const char *path, const char *query, const char *body)
{
    static Buf page;
    char where[300];
    if (!root) {
        km_per_deg_lon = 111.32 * cos(LAT0 * PI / 180.0);
        init_data();
    }
    free(page.p);
    page = (Buf){ 0 };
    int status = render_page(post, path, query, body, &page, where);
    if (status == 303) bput(&page, where);
    if (status == 404) page_tree(&page, "");
    return page.p;
}
#else
static void handle(sock_t c)
{
    char req[REQ_MAX + 1];
    size_t got = 0, hdr_end = 0;
    long clen = 0;

    for (;;) {                                       /* read the whole request */
        if (!hdr_end) {
            req[got] = '\0';
            char *e = strstr(req, "\r\n\r\n");
            if (e) {
                hdr_end = (size_t)(e - req) + 4;
                char v[32];
                int has_length = header_value(req, "Content-Length", v, sizeof v);
                if (has_length < 0 || (has_length && !content_length(v, &clen))) {
                    respond_error(c, 400, "Bad Request", "Invalid Content-Length."); return;
                }
                if (header_value(req, "Transfer-Encoding", v, sizeof v)) {
                    respond_error(c, 400, "Bad Request", "Transfer-Encoding is not supported."); return;
                }
                if (clen > BODY_MAX || (size_t)clen > REQ_MAX - hdr_end) {
                    respond_error(c, 413, "Payload Too Large", "That request is too big."); return;
                }
            }
        }
        if (hdr_end && got >= hdr_end + (size_t)clen) break;
        if (got >= REQ_MAX) { respond_error(c, 413, "Payload Too Large", "That request is too big."); return; }
        if (!wait_readable(c, 2)) return;            /* idle connection: give up */
        int n = (int)recv(c, req + got, (int)(REQ_MAX - got), 0);
        if (n <= 0) return;
        if (memchr(req + got, '\0', (size_t)n)) {
            respond_error(c, 400, "Bad Request", "NUL bytes are not allowed in a request."); return;
        }
        got += (size_t)n;
    }
    req[hdr_end + (size_t)clen] = '\0';

    char method[8], target[1024];
    if (sscanf(req, "%7s %1023s", method, target) != 2 || target[0] != '/') {
        respond_error(c, 400, "Bad Request", "The request could not be understood.");
        return;
    }
    if (strlen(target) >= 1023) { respond_error(c, 414, "URI Too Long", "That address is too long."); return; }

    char host[128], origin[128];
    if (header_value(req, "Host", host, sizeof host) && !local_name(host, 0)) {
        respond_error(c, 403, "Forbidden", "This server only answers pages opened on this computer.");
        return;
    }
    int is_post = !strcmp(method, "POST");
    if (!is_post && strcmp(method, "GET")) {
        respond(c, 405, "Method Not Allowed", "text/plain; charset=utf-8", "Use GET or POST.\n", 17, "Allow: GET, POST\r\n");
        return;
    }
    if (is_post && header_value(req, "Origin", origin, sizeof origin) && !local_name(origin, 1)) {
        respond_error(c, 403, "Forbidden", "Forms from other websites are not accepted.");
        return;
    }

    char *qs = strchr(target, '?');
    if (qs) *qs++ = '\0'; else qs = target + strlen(target);
    const char *body = req + hdr_end;

    if (!is_post && !strcmp(target, "/style.css")) {
        serve_asset(c, "style.css", "text/css; charset=utf-8");
    } else if (!is_post && !strcmp(target, "/map.js")) {
        serve_asset(c, "map.js", "text/javascript; charset=utf-8");
    } else {
        Buf page = { 0 };
        char where[300];
        int status = render_page(is_post, target, qs, body, &page, where);
        if (status == 303) redirect(c, where);
        else if (status == 404) respond_error(c, 404, "Not Found", "There is no such page.");
        else respond_html(c, status, status == 200 ? "OK" : "Bad Request", &page);
        free(page.p);
    }
}

static int serve(int port)
{
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) { fputs("Could not start Winsock.\n", stderr); return 1; }
#else
    signal(SIGPIPE, SIG_IGN);                        /* a closed browser tab must not kill us */
#endif
    sock_t ls = socket(AF_INET, SOCK_STREAM, 0);
    if (ls == BAD_SOCK) { fputs("Could not create a socket.\n", stderr); return 1; }
#ifndef _WIN32
    int yes = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, sizeof yes);
#endif
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);   /* this computer only */
    addr.sin_port = htons((unsigned short)port);
    if (bind(ls, (struct sockaddr *)&addr, sizeof addr) != 0 || listen(ls, 16) != 0) {
        fprintf(stderr, "Could not listen on port %d (is it already in use? try: resq_web %d)\n", port, port + 1);
        return 1;
    }
    printf("ResQ-Locator web UI is running.\n  Open  http://localhost:%d  in your browser.\n  Press Ctrl+C to stop.\n", port);
    fflush(stdout);
    for (;;) {                                       /* one request at a time */
        sock_t c = accept(ls, NULL, NULL);
        if (c == BAD_SOCK) continue;
        handle(c);
#ifdef _WIN32
        shutdown(c, SD_SEND);
#else
        shutdown(c, SHUT_WR);
#endif
        CLOSE_SOCK(c);
    }
}

int main(int argc, char **argv)
{
    if (argc > 1) {
        if (argc != 2 || !parse_int(argv[1], 1024, 65535, &g_port)) {
            fprintf(stderr, "Usage: %s [port from 1024 to 65535]\n", argv[0]);
            return 1;
        }
    }
    FILE *css = fopen("style.css", "rb");
    if (!css) {
        fputs("style.css not found. Start this program from the folder that contains style.css.\n", stderr);
        return 1;
    }
    fclose(css);

    km_per_deg_lon = 111.32 * cos(LAT0 * PI / 180.0);
    init_data();
    return serve(g_port);
}
#endif
