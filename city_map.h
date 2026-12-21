/* Original schematic Bengaluru basemap. Approximate geographic anchors keep
 * the illustration aligned with service pins at every zoom level. This is
 * not Google map data, road geometry, or a source of navigation directions. */
typedef struct { double lat, lon; } MapPoint;

static void city_path(Buf *b, const char *cls, const MapPoint *p, size_t n)
{
    bf(b, "<path class=\"%s\" d=\"", cls);
    for (size_t i = 0; i < n; ++i) {
        double x = (p[i].lon - LON0) * km_per_deg_lon;
        double y = (p[i].lat - LAT0) * KM_PER_DEG_LAT;
        bf(b, "%c%.1f %.1f", i ? 'L' : 'M', PX(x), PY(y));
    }
    bput(b, "\"/>");
}

static void city_map(Buf *b)
{
    static const MapPoint mysore[] = {{12.895,77.455},{12.914,77.482},{12.924,77.499},{12.935,77.520},{12.946,77.540},{12.960,77.560},{12.968,77.577}};
    static const MapPoint ring[] = {{12.914,77.505},{12.958,77.511},{13.008,77.527},{13.035,77.555},{13.043,77.591},{13.025,77.632},{13.003,77.670},{12.961,77.697},{12.920,77.672},{12.903,77.625},{12.905,77.575},{12.914,77.535},{12.914,77.505}};
    static const MapPoint tumkur[] = {{12.976,77.572},{13.000,77.570},{13.024,77.549},{13.056,77.519},{13.090,77.490}};
    static const MapPoint bellary[] = {{12.978,77.592},{13.007,77.589},{13.043,77.591},{13.075,77.596},{13.110,77.600}};
    static const MapPoint hosur[] = {{12.972,77.594},{12.951,77.608},{12.934,77.623},{12.915,77.637},{12.881,77.659},{12.846,77.674}};
    static const MapPoint banner[] = {{12.969,77.587},{12.944,77.598},{12.917,77.600},{12.888,77.598},{12.850,77.588}};
    static const MapPoint oldairport[] = {{12.976,77.599},{12.973,77.615},{12.963,77.640},{12.958,77.659},{12.956,77.700},{12.966,77.746}};
    static const MapPoint oldmadras[] = {{12.982,77.605},{12.991,77.630},{13.001,77.659},{13.009,77.695},{13.022,77.735}};
    static const MapPoint metro[] = {{12.914,77.481},{12.924,77.499},{12.941,77.529},{12.957,77.537},{12.974,77.548},{12.976,77.572},{12.980,77.590},{12.976,77.607},{12.978,77.640},{13.000,77.668},{12.990,77.710},{12.996,77.755}};
    static const struct { const MapPoint *p; size_t n; } roads[] = {
        {mysore,sizeof mysore/sizeof *mysore},{ring,sizeof ring/sizeof *ring},
        {tumkur,sizeof tumkur/sizeof *tumkur},{bellary,sizeof bellary/sizeof *bellary},
        {hosur,sizeof hosur/sizeof *hosur},{banner,sizeof banner/sizeof *banner},
        {oldairport,sizeof oldairport/sizeof *oldairport},{oldmadras,sizeof oldmadras/sizeof *oldmadras}
    };
    static const struct { const char *name; double lat, lon; } areas[] = {
        {"KENGERI",12.902,77.473},{"RVCE",12.927,77.495},
        {"RR NAGAR",12.915,77.523},{"NAGARBHAVI",12.973,77.510},
        {"VIJAYANAGAR",12.987,77.535},{"YESHWANTHPUR",13.032,77.541},
        {"MALLESHWARAM",13.011,77.566},{"HEBBAL",13.052,77.593},
        {"MAJESTIC",12.982,77.565},{"BENGALURU",12.986,77.605},
        {"BASAVANAGUDI",12.946,77.564},{"JAYANAGAR",12.918,77.581},
        {"JP NAGAR",12.884,77.578},{"KORAMANGALA",12.923,77.623},
        {"INDIRANAGAR",12.989,77.644},{"BELLANDUR",12.922,77.675},
        {"WHITEFIELD",12.975,77.747},{"ELECTRONIC CITY",12.850,77.673},
        {"YELAHANKA",13.103,77.594}
    };
    static const struct { const char *name, *cls; double lat, lon, rx, ry; } land[] = {
        {"Cubbon Park","park",12.974,77.592,0.8,0.9},
        {"Lalbagh","park",12.949,77.585,0.8,0.7},
        {"University campus","park",12.949,77.498,1.4,1.6},
        {"Hebbal Lake","lake",13.047,77.584,0.9,0.4},
        {"Ulsoor Lake","lake",12.983,77.622,0.55,0.7},
        {"Bellandur Lake","lake",12.944,77.666,1.8,0.65},
        {"Kengeri Lake","lake",12.911,77.487,0.4,0.5}
    };
    bput(b, "<g class=\"city-base\" aria-label=\"Schematic Bengaluru streets and neighborhoods\">");
    for (size_t i = 0; i < sizeof land/sizeof *land; ++i) {
        double x = PX((land[i].lon-LON0)*km_per_deg_lon);
        double y = PY((land[i].lat-LAT0)*KM_PER_DEG_LAT);
        bf(b,"<ellipse class=\"%s\" cx=\"%.1f\" cy=\"%.1f\" rx=\"%.1f\" ry=\"%.1f\"><title>%s (schematic)</title></ellipse>",land[i].cls,x,y,land[i].rx/mp_k,land[i].ry/mp_k,land[i].name);
    }
    /* Small illustrative streets, deliberately regular rather than real data. */
    for (int i = 0; i < 17; ++i) {
        double lon = 77.47 + i * .014;
        MapPoint street[] = {{12.875,lon},{12.930,lon+.006},{12.975,lon-.003},{13.065,lon+.005}};
        city_path(b,"street",street,4);
    }
    for (int i = 0; i < 16; ++i) {
        double lat = 12.88 + i * .012;
        MapPoint street[] = {{lat,77.46},{lat+.003,77.54},{lat-.004,77.62},{lat+.005,77.74}};
        city_path(b,"street",street,4);
    }
    for (size_t i = 0; i < sizeof roads/sizeof *roads; ++i) city_path(b,"road-casing",roads[i].p,roads[i].n);
    for (size_t i = 0; i < sizeof roads/sizeof *roads; ++i) city_path(b,"road",roads[i].p,roads[i].n);
    city_path(b,"metro",metro,sizeof metro/sizeof *metro);
    for (size_t i = 0; i < sizeof areas/sizeof *areas; ++i) {
        double x = PX((areas[i].lon-LON0)*km_per_deg_lon);
        double y = PY((areas[i].lat-LAT0)*KM_PER_DEG_LAT);
        if (x > 48 && x < MAP_PW-48 && y > 20 && y < MAP_PH-20)
            bf(b,"<text class=\"district\" x=\"%.1f\" y=\"%.1f\">%s</text>",x,y,areas[i].name);
    }
    bput(b,"</g>");
}
