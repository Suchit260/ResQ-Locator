/* Include the real implementation so these checks exercise its static helpers.
   Run only through run_tests.py: it supplies an isolated data directory. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

static int fail_next_close;
static int checked_close(FILE *f)
{
    int result = fclose(f);
    if (fail_next_close) {
        fail_next_close = 0;
        errno = EIO;
        return EOF;
    }
    return result;
}

#define fclose checked_close
#define main application_main
#ifdef TEST_TERMINAL
#include "../resq_locator.c"
#else
#include "../resq_web.c"
#endif
#undef main
#undef fclose

static int checks;
#define CHECK(condition) do { \
    checks++; \
    if (!(condition)) { \
        fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition); \
        exit(1); \
    } \
} while (0)

static void write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    CHECK(f != NULL);
    CHECK(fputs(text, f) >= 0);
    CHECK(fclose(f) == 0);
}

static void read_text(const char *path, char *out, size_t cap)
{
    FILE *f = fopen(path, "rb");
    CHECK(f != NULL);
    size_t n = fread(out, 1, cap - 1, f);
    CHECK(!ferror(f));
    out[n] = '\0';
    CHECK(fclose(f) == 0);
}

static void test_csv(void)
{
    write_text(DATAFILE,
        "type,name,lat,lon\n"
        "Hospital,Good,12.9237123456789,77.4989123456789\n"
        "Hospital,NaN,nan,77.5\n"
        "Hospital,Infinite,12.9,inf\n"
        "Hospital,Outside city,14,77.5\n"
        "Hospital,Trailing junk,12.9,77.5oops\n"
        "Hospital,Extra column,12.9,77.5,garbage\n"
        "Hospital,   ,12.9,77.5\n"
        "Hospital,Control\tname,12.9,77.5\n"
        "Unknown,Wrong type,12.9,77.5\n");
    FILE *f = fopen(DATAFILE, "a");
    CHECK(f != NULL);
    for (int i = 0; i < 199; i++) fputc('x', f);
    fputs("Hospital,Fake continuation,12.9,77.5\n", f);
    fputs("Police,Final row,13,77.6", f); /* no final newline */
    CHECK(fclose(f) == 0);
    int n = -1;
    Service *a = load_file(&n);
    CHECK(a != NULL && n == 2);
    CHECK(!strcmp(a[0].name, "Good"));
    CHECK(!strcmp(a[1].name, "Final row"));
    root = kd_build(a, 0, n, 0);
    n_services = n;
    free(a);

    CHECK(save_file());
    a = load_file(&n);
    CHECK(a != NULL && n == 2);
    int found = 0;
    for (int i = 0; i < n; i++) if (!strcmp(a[i].name, "Good")) {
        CHECK(a[i].lat == 12.9237123456789);
        CHECK(a[i].lon == 77.4989123456789);
        found = 1;
    }
    CHECK(found);
    free(a);
    CHECK(save_file()); /* replacement of an existing database */
    char before[1024], after[1024];
    read_text(DATAFILE, before, sizeof before);
    root->svc.lat = 13.1;
    fail_next_close = 1;
    CHECK(!save_file()); /* simulate a delayed disk write/flush failure */
    read_text(DATAFILE, after, sizeof after);
    CHECK(!strcmp(before, after));
    f = fopen(DATAFILE ".tmp", "r");
    CHECK(f == NULL);
    kd_free(root);
    root = NULL;
    n_services = 0;
    CHECK(remove(DATAFILE) == 0);
    n = -1;
    CHECK(load_file(&n) == NULL && n == 0);
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static void test_searches(void)
{
    enum { N = 80 };
    Service original[N], working[N];
    srand(41);
    for (int i = 0; i < N; i++) {
        memset(&original[i], 0, sizeof original[i]);
        snprintf(original[i].name, sizeof original[i].name, "Service %d", i);
        original[i].type = (Type)(i % NTYPES);
        /* Repeated coordinates exercise equality at KD-tree split planes. */
        original[i].lat = 12.8 + (i % 10) * .02;
        original[i].lon = 77.4 + (i % 8) * .04;
        project(&original[i]);
    }
    memcpy(working, original, sizeof working);
    root = kd_build(working, 0, N - 10, 0);
    for (int i = N - 10; i < N; i++) root = kd_insert(root, &original[i], 0);
    n_services = N;
    for (int q = 0; q < 40; q++) {
        double qx = q == 0 ? original[0].x : 40 * r01() - 20;
        double qy = q == 0 ? original[0].y : 40 * r01() - 20;
        for (type_filter = -1; type_filter < NTYPES; type_filter++) {
            double expected[N];
            int count = 0;
            for (int i = 0; i < N; i++) {
                if (type_filter >= 0 && (int)original[i].type != type_filter) continue;
                double dx = qx - original[i].x, dy = qy - original[i].y;
                expected[count++] = dx * dx + dy * dy;
            }
            qsort(expected, (size_t)count, sizeof *expected, cmp_double);
            for (cur_k = 1; cur_k <= MAXK; cur_k++) {
                nhits = visited = 0;
                knn(root, qx, qy, 0);
                CHECK(nhits == cur_k);
                CHECK(visited <= N);
                for (int i = 0; i < nhits; i++) {
                    CHECK(fabs(hits[i].d2 - expected[i]) < 1e-9);
                    CHECK(type_filter < 0 || (int)hits[i].node->svc.type == type_filter);
                    for (int j = 0; j < i; j++) CHECK(hits[i].node != hits[j].node);
                }
            }
            double radius = q == 0 ? 0 : q * .7;
            int expected_count = 0;
            while (expected_count < count && expected[expected_count] <= radius * radius) expected_count++;
            Hit out[N];
            int got = range(root, qx, qy, radius, 0, out, N, 0);
            CHECK(got == expected_count);
            qsort(out, (size_t)got, sizeof *out, cmp_hit);
            for (int i = 0; i < got; i++) CHECK(fabs(out[i].d2 - expected[i]) < 1e-9);
        }
    }
    kd_free(root);
    root = NULL;
    n_services = 0;
    cur_k = MAXK;
    nhits = 0;
    knn(root, 0, 0, 0);
    CHECK(nhits == 0);
    double low = 1, high = 0;
    for (int i = 0; i < 10000; i++) {
        double value = r01();
        if (value < low) low = value;
        if (value > high) high = value;
    }
    CHECK(low >= 0 && low < .1 && high > .9 && high < 1);
}

#ifndef TEST_TERMINAL
static void test_web_input(void)
{
    char out[128];
    CHECK(param("sname=%E0%B2%95%E0%B2%A8%E0%B3%8D%E0%B2%A8%E0%B2%A1", "sname", out, sizeof out) == 1);
    CHECK(strlen(out) == 15);
    char encoded[200] = "sname=";
    for (int i = 0; i < 47; i++) strcat(encoded, "%41");
    CHECK(param(encoded, "sname", out, 48) == 1);
    CHECK(strlen(out) == 47);
    CHECK(param("x=123456", "x", out, 4) == -1 && !out[0]);
    CHECK(param("x=12%003", "x", out, sizeof out) == -1);
    CHECK(param("x=%", "x", out, sizeof out) == -1);
    CHECK(param("x=%A", "x", out, sizeof out) == -1);
    CHECK(param("x=%GG", "x", out, sizeof out) == -1);
    CHECK(param("x=A%26B+C", "x", out, sizeof out) == 1 && !strcmp(out, "A&B C"));
    int iv = 9;
    double dv = 9;
    CHECK(!parse_int("   ", 0, 6, &iv) && iv == 9);
    CHECK(!parse_double("   ", 0, 20, &dv) && dv == 9);
    CHECK(!parse_int("99999999999999999999999", 0, INT_MAX, &iv));
    CHECK(!parse_int("8080junk", 1024, 65535, &iv));
    CHECK(parse_int("8080\t", 1024, 65535, &iv) && iv == 8080);
    CHECK(!parse_double("nan", 0, 20, &dv));
    CHECK(!parse_double("inf", 0, 20, &dv));
    CHECK(!parse_double("1e-9999", 0, 20, &dv));
    Query q;
    Buf errs = { 0 };
    parse_query("lat=nan&splits=+++", &q, &errs);
    CHECK(errs.len > 0 && q.lat == PLACE[0].lat && q.splits == 0);
    free(errs.p);
    sanitize_name(" ,\t,\r\n ", out, sizeof out);
    CHECK(!out[0]);
    sanitize_name("  A,B\t ", out, sizeof out);
    CHECK(!strcmp(out, "A B"));
    sanitize_name("\xE0\xB2\x95\xE0\xB2\xA8", out, 5);
    CHECK(strlen(out) == 3); /* do not split a UTF-8 character */
    long length = -1;
    CHECK(content_length("0", &length) && length == 0);
    CHECK(content_length("4096", &length) && length == 4096);
    CHECK(!content_length("1oops", &length));
    CHECK(!content_length("+1", &length));
    CHECK(!content_length("-1", &length));
    CHECK(!content_length("", &length));
    CHECK(!content_length("99999999999999999999999999", &length));
    CHECK(header_value("GET / HTTP/1.1\r\nHost: localhost:8080 \t\r\n\r\n", "Host", out, sizeof out) == 1);
    CHECK(!strcmp(out, "localhost:8080"));
    CHECK(header_value("GET / HTTP/1.1\r\nHost: a\r\nHost: b\r\n\r\n", "Host", out, sizeof out) == -1 && !out[0]);
    CHECK(header_value("GET / HTTP/1.1\r\nHost: abcdef\r\n\r\n", "Host", out, 4) == -1 && !out[0]);
    CHECK(header_value("GET / HTTP/1.1\r\n\r\nHost: body", "Host", out, sizeof out) == 0);
}
#else
static void test_terminal_input(void)
{
    write_text("input.txt", "   \n3\n   \n2.5\n");
    CHECK(freopen("input.txt", "r", stdin) != NULL);
    CHECK(read_int("", 0, 7) == 3);
    CHECK(read_double("", 0, 20) == 2.5);
    fclose(stdin);
    CHECK(remove("input.txt") == 0);
}
#endif

int main(void)
{
    km_per_deg_lon = 111.32 * cos(LAT0 * PI / 180.0);
    test_csv();
    test_searches();
#ifdef TEST_TERMINAL
    test_terminal_input();
#else
    test_web_input();
#endif
    printf("PASS: %d regression assertions\n", checks);
    return 0;
}
