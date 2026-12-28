/* Native portrait views share a CPU-only G5S1 preview. Never fetch from a
 * paint/dirty-rect path: only BottomGen5Update requests the asynchronous
 * worker, and DrawGen5Portrait consumes the cached frame of the exact key. */
static CtrGen5Preview sMenuGen5;
static u16 sMenuGen5National;
static u8 sMenuGen5Form;
static bool8 sMenuGen5Shiny;

static u16 MenuGen5National(u16 species)
{
    if (species == SPECIES_NONE || species == SPECIES_EGG || species >= NUM_SPECIES)
        return 0;
    return SpeciesToNationalPokedexNum(species);
}

static u8 MenuGen5Form(u16 species, u32 pid)
{
    return CtrGen5_ResolveForm(MenuGen5National(species), pid, 0u, FALSE);
}

static u32 MenuDexPersonality(u16 species)
{
    return species == SPECIES_UNOWN && gSaveBlock2Ptr != NULL ? gSaveBlock2Ptr->pokedex.unownPersonality : 0u;
}

static bool8 MenuGen5MatchesForm(u16 species, u8 form, bool8 shiny)
{
    return sMenuGen5.version != 0u && sMenuGen5National == MenuGen5National(species)
        && sMenuGen5Form == form && sMenuGen5Shiny == shiny;
}

static bool8 MenuGen5Matches(u16 species, u32 pid, bool8 shiny)
{
    return MenuGen5MatchesForm(species, MenuGen5Form(species,pid), shiny);
}

static bool8 DrawGen5PortraitForm(u16 species, u8 form, bool8 shiny, int x, int y, int size)
{
    if (!MenuGen5MatchesForm(species, form, shiny))
        return FALSE;
    /* Canvas is RGBA5551, destination RGB565. Preserve transparency,
     * preserve the converter's fixed center and foot baseline. */
    for (int dy = 0; dy < size; ++dy)
    {
        int sy = dy * (int)CTR_GEN5_DIM / size + (int)sMenuGen5.baselineY - 120;
        if (sy < 0 || sy >= (int)CTR_GEN5_DIM)
            continue;
        for (int dx = 0; dx < size; ++dx)
        {
            unsigned sx = (unsigned)dx * CTR_GEN5_DIM / (unsigned)size;
            u8 index = sMenuGen5.indices[sy * CTR_GEN5_DIM + sx];
            u16 c;
            if (!index)
                continue;
            c = sMenuGen5.palette[index];
            if (c & 1u)
                Put(x + dx, y + dy, (u16)((c & 0xFFC0u) | ((c >> 5) & 0x20u) | ((c >> 1) & 0x1Fu)));
        }
    }
    return TRUE;
}

static bool8 DrawGen5Portrait(u16 species, u32 pid, bool8 shiny, int x, int y, int size)
{
    return DrawGen5PortraitForm(species, MenuGen5Form(species,pid), shiny,x,y,size);
}

static void BottomGen5Update(const ViewState *s)
{
    u16 species = SPECIES_NONE;
    u32 pid = 0u, previous = sMenuGen5.version;
    bool8 shiny = FALSE, speedForm = FALSE;
    if (s->native == NATIVE_SUMMARY && !s->sv.loading && !s->sv.isEgg)
    {
        species = s->sv.species;
        pid = s->sv.pid;
        shiny = s->sv.shiny;
        speedForm = s->sv.deoxysSpeed;
    }
    else if (s->native == NATIVE_DEX && s->dx.state != CTR_DEX_VIEW_SIZE)
    {
        species = s->dx.species;
        pid = MenuDexPersonality(species);
    }
    else if (s->mode == MODE_NAMING && (s->nm.use == NAMING_SCREEN_CAUGHT_MON
             || s->nm.use == NAMING_SCREEN_NICKNAME))
    {
        species = s->nm.species;
        pid = s->nm.personality;
        shiny = s->nm.shiny;
        speedForm = s->nm.deoxysSpeed;
    }
    else if (s->mode == MODE_PAD && s->fac.screen && s->fac.loaded
             && s->fac.focus < s->fac.count)
    {
        species = s->fac.species[s->fac.focus];
        pid = s->fac.personality[s->fac.focus];
        shiny = s->fac.shiny;
    }
    sMenuGen5National = MenuGen5National(species);
    sMenuGen5Form = CtrGen5_ResolveForm(sMenuGen5National,pid,0u,speedForm);
    sMenuGen5Shiny = shiny;
    CtrGen5_PreviewFrame(sMenuGen5National, sMenuGen5Form, shiny, &sMenuGen5);
    if (previous != sMenuGen5.version)
    {
        if (s->native == NATIVE_SUMMARY || s->native == NATIVE_DEX)
            sAreaRedraw = TRUE;
        else if (s->mode == MODE_NAMING)
            sForceRedraw = TRUE;
    }
}
