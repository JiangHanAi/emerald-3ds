/* Native portrait views share a CPU-only G5S1 preview. Never fetch from a
 * paint/dirty-rect path: only BottomGen5Update requests the asynchronous
 * worker, and DrawGen5Portrait consumes the cached frame of the exact key. */
static CtrGen5Preview sMenuGen5;
static u16 sMenuGen5National;
static u8 sMenuGen5Form;
static bool8 sMenuGen5Shiny;
static CtrGen5Box sMenuRef;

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
    return (sMenuGen5.pending || sMenuGen5.version) && sMenuGen5National == MenuGen5National(species)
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
    if (!sMenuGen5.version || !CtrGen5_BoxValid(sMenuRef)) return TRUE;
    /* Sample the opaque animation directly at the destination resolution.
     * Factory's 2x panel never receives an intermediate 64px image. */
    CtrGen5Box src=sMenuGen5.bounds;
    CtrGen5Box ref={sMenuRef.x0*size/64,sMenuRef.y0*size/64,sMenuRef.x1*size/64,sMenuRef.y1*size/64};
    CtrGen5Box dst=CtrGen5_FitPortrait(src,ref);
    u8 xmap[128]; /* largest native portrait is the 128px factory card */
    if (size>(int)sizeof(xmap)) return FALSE;
    for (int dx=dst.x0;dx<dst.x1;++dx)
        xmap[dx]=src.x0+CtrGen5_SampleAxis(dx-dst.x0,dst.x1-dst.x0,src.x1-src.x0);
    for (int dy=dst.y0;dy<dst.y1;++dy)
    {
        int sy=src.y0+CtrGen5_SampleAxis(dy-dst.y0,dst.y1-dst.y0,src.y1-src.y0);
        for (int dx=dst.x0;dx<dst.x1;++dx)
        {
            int sx=xmap[dx];
            u16 c=sMenuGen5.palette[sMenuGen5.indices[sy*CTR_GEN5_DIM+sx]];
            if (c&1u) Put(x+dx,y+dy,(u16)((c&0xFFC0u)|((c>>5)&0x20u)|((c>>1)&0x1Fu)));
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
    bool8 shiny = FALSE, speedForm = FALSE, wasPending = sMenuGen5.pending;
    bool8 previousRef = CtrGen5_BoxValid(sMenuRef);
    u16 picSpecies = SPECIES_NONE;
    const u8 *live = NULL;
    if (s->native == NATIVE_SUMMARY && !s->sv.loading && !s->sv.isEgg)
    {
        species = s->sv.species;
        pid = s->sv.pid;
        shiny = s->sv.shiny;
        speedForm = s->sv.deoxysSpeed;
        picSpecies = SummaryPicSpecies(&s->sv);
        live = s->sv.picTiles;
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
        picSpecies = FacPicSpecies(species,pid);
    }
    u16 nat=MenuGen5National(species);
    u8 form=CtrGen5_ResolveForm(nat,pid,0u,speedForm);
    if (nat!=sMenuGen5National || form!=sMenuGen5Form || shiny!=sMenuGen5Shiny)
        sMenuRef=(CtrGen5Box){0,0,0,0};
    sMenuGen5National = nat;
    sMenuGen5Form = form;
    sMenuGen5Shiny = shiny;
    CtrGen5_PreviewFrame(sMenuGen5National, sMenuGen5Form, shiny, &sMenuGen5);
    if (sMenuGen5.version && !CtrGen5_BoxValid(sMenuRef))
    {
        int slot=FrontPic(picSpecies ? picSpecies : species,shiny);
        const u8 *tiles = slot>=0 ? sFronts[slot].tiles : live;
        if (tiles) sMenuRef=CtrGen5_TileBounds(tiles);
        if (!CtrGen5_BoxValid(sMenuRef))
            for (unsigned i=0;i<FRONT_SLOTS;++i)
                if (sFronts[i].loaded && sFronts[i].species==(picSpecies?picSpecies:species) &&
                    sFronts[i].shiny==shiny)
                {
                    /* If the original itself is unavailable/empty there is no
                     * measurable footprint. Use its authored 64px box only
                     * after the original lookup finishes, never as a first frame. */
                    sMenuRef=(CtrGen5Box){0,0,64,64};
                    break;
                }
        /* A transparent/invalid original has no visible size to borrow. Never
         * flash unrelated art; allow the original cache its normal warm-up. */
    }
    if (previous != sMenuGen5.version || wasPending != sMenuGen5.pending ||
        previousRef != CtrGen5_BoxValid(sMenuRef))
    {
        if (s->native == NATIVE_SUMMARY || s->native == NATIVE_DEX)
            sAreaRedraw = TRUE;
        else if (s->mode == MODE_NAMING)
            sForceRedraw = TRUE;
    }
}
