#include "history.h"

#include <math.h>
#include <string.h>

_Static_assert(sizeof(float) == 4, "History format requires 32-bit floats");
static const uint8_t magic[8] = {'W','S','H','O','T','2','0',0};

static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}
static void put32(uint8_t *p, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) p[i] = (uint8_t)(value >> (8*i));
}
static float get_float(const uint8_t *p) {
    uint32_t bits = get32(p); float value; memcpy(&value, &bits, 4); return value;
}
static void put_float(uint8_t *p, float value) {
    uint32_t bits; memcpy(&bits, &value, 4); put32(p, bits);
}
static uint32_t crc32(const uint8_t *p, size_t size) {
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < size; ++i) {
        crc ^= p[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
    }
    return ~crc;
}
static bool valid_record(const history_record_t *r) {
    if (!r->session || !r->shot || r->duration_ms < 100 ||
        r->duration_ms > SHOT_MAX_DURATION_MS || r->time_to_peak_ms > r->duration_ms ||
        !r->samples || (uint64_t)r->missing * 20 > r->samples ||
        r->flex_min > r->flex_max || r->flex_max > 4095 ||
        !isfinite(r->peak_speed_dps) || r->peak_speed_dps < 0 ||
        !isfinite(r->peak_accel_g) || r->peak_accel_g < 0) return false;
    for (unsigned i = 0; i < 3; ++i)
        if (!isfinite(r->peak_axis_dps[i]) || r->peak_axis_dps[i] < 0) return false;
    return true;
}

bool history_add(history_t *h, const shot_view_t *s, uint32_t session, uint32_t now) {
    if (!h || !s || s->phase != SHOT_COMPLETE || h->count > HISTORY_LIMIT) return false;
    if (h->count && h->records[h->count-1].session == session &&
        h->records[h->count-1].shot == s->completed_count) return false;
    const shot_result_t *v = &s->result;
    history_record_t r = {
        .session=session, .shot=s->completed_count, .session_ms=now,
        .duration_ms=v->duration_ms, .time_to_peak_ms=v->time_to_peak_ms,
        .samples=v->sample_count, .missing=v->missing_samples,
        .gaps=v->timing_gaps, .max_gap_ms=v->max_sample_gap_ms,
        .peak_speed_dps=v->peak_speed_dps, .peak_accel_g=v->peak_accel_g,
        .flex_min=v->flex_min, .flex_max=v->flex_max, .near_range_limit=v->near_range_limit,
    };
    memcpy(r.peak_axis_dps, v->peak_axis_dps, sizeof(r.peak_axis_dps));
    if (!valid_record(&r)) return false;
    if (h->count == HISTORY_LIMIT) {
        memmove(h->records, h->records+1, (HISTORY_LIMIT-1)*sizeof(r));
        --h->count;
    }
    h->records[h->count++] = r;
    ++h->revision;
    return true;
}

void history_stats(const history_t *h, history_stats_t *s) {
    memset(s, 0, sizeof(*s));
    s->count = h->count;
    float m2 = 0;
    for (unsigned i = 0; i < h->count; ++i) {
        const history_record_t *r = &h->records[i];
        float n = (float)(i+1), delta = r->duration_ms - s->mean_duration_ms;
        s->mean_duration_ms += delta/n;
        m2 += delta*(r->duration_ms - s->mean_duration_ms);
        s->mean_peak_speed_dps += (r->peak_speed_dps-s->mean_peak_speed_dps)/n;
        s->mean_peak_accel_g += (r->peak_accel_g-s->mean_peak_accel_g)/n;
        for (unsigned a = 0; a < 3; ++a)
            s->mean_peak_axis_dps[a] += (r->peak_axis_dps[a]-s->mean_peak_axis_dps[a])/n;
    }
    if (h->count > 1 && s->mean_duration_ms > 0)
        s->duration_variation_percent = 100*sqrtf(fmaxf(0,m2)/(float)h->count)/s->mean_duration_ms;
}

bool history_encode(const history_t *h, uint8_t *p, size_t size) {
    if (!h || !p || size != HISTORY_BYTES || h->count > HISTORY_LIMIT) return false;
    memset(p, 0, size); memcpy(p, magic, sizeof(magic));
    put32(p+8, 1); put32(p+12, h->revision); put32(p+16, h->count); put32(p+20, 64);
    for (unsigned i = 0; i < h->count; ++i) {
        const history_record_t *r = &h->records[i];
        if (!valid_record(r)) return false;
        uint8_t *b = p+24+i*64;
        const uint32_t words[] = {r->session,r->shot,r->session_ms,r->duration_ms,
            r->time_to_peak_ms,r->samples,r->missing,r->gaps,r->max_gap_ms};
        for (unsigned j=0;j<9;++j) put32(b+4*j,words[j]);
        put_float(b+36,r->peak_speed_dps); put_float(b+40,r->peak_accel_g);
        for (unsigned a=0;a<3;++a) put_float(b+44+4*a,r->peak_axis_dps[a]);
        put32(b+56,(uint32_t)r->flex_min | (uint32_t)r->flex_max<<16);
        put32(b+60,r->near_range_limit ? 1u : 0u);
    }
    put32(p+size-4,crc32(p,size-4)); return true;
}

bool history_decode(history_t *h, const uint8_t *p, size_t size) {
    if (!h || !p || size != HISTORY_BYTES || memcmp(p,magic,sizeof(magic)) ||
        get32(p+8)!=1 || get32(p+20)!=64 || get32(p+16)>HISTORY_LIMIT ||
        get32(p+size-4)!=crc32(p,size-4)) return false;
    memset(h,0,sizeof(*h)); h->revision=get32(p+12); h->count=get32(p+16);
    for (unsigned i=0;i<h->count;++i) {
        const uint8_t *b=p+24+i*64; history_record_t *r=&h->records[i];
        r->session=get32(b); r->shot=get32(b+4); r->session_ms=get32(b+8);
        r->duration_ms=get32(b+12); r->time_to_peak_ms=get32(b+16);
        r->samples=get32(b+20); r->missing=get32(b+24); r->gaps=get32(b+28);
        r->max_gap_ms=get32(b+32); r->peak_speed_dps=get_float(b+36);
        r->peak_accel_g=get_float(b+40);
        for (unsigned a=0;a<3;++a) r->peak_axis_dps[a]=get_float(b+44+4*a);
        uint32_t flex=get32(b+56), flags=get32(b+60);
        r->flex_min=(uint16_t)flex; r->flex_max=(uint16_t)(flex>>16);
        r->near_range_limit=flags!=0;
        if (flags>1 || !valid_record(r)) return false;
    }
    return true;
}
