
bool gic_v3_spi_state(uint32_t intid, unsigned *enabled, unsigned *pending);
int gic_v3_spi_route_report(uint32_t intid, const char *label, char *text, unsigned size);

bool
gic_v3_spi_state(uint32_t intid, unsigned *enabled, unsigned *pending)
{
    struct gic_v3_spi_state state;
    if (gic_v3_spi_snapshot(intid, &state) != KERN_SUCCESS) return false;
    *enabled = state.enabled;
    *pending = state.pending;
    return true;
}

int
gic_v3_spi_route_report(uint32_t intid, const char *label, char *text, unsigned size)
{
    struct gic_v3_spi_state state;
    if (gic_v3_spi_snapshot(intid, &state) != KERN_SUCCESS) return -1;
    return snprintf(text, size, "%s_edge=%u %s_active=%u %s_route=%#llx %s_attached=%u",
        label, state.config >> 1, label, state.active, label, state.router, label, state.owned);
}
