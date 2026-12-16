    // where scripts and data are looked for, in load order
    for (const char *d : {"", "/map", "/verify/Base.SC2Data", "/achievements/Base.SC2Data", "/al/Base.SC2Data", "/sc2/mods/core.sc2mod/base.sc2data", "/sc2/mods/liberty.sc2mod/base.sc2data"}) roots.push_back(*d ? work + d : src);
    for (const char *d : {"/sc2/mods/core.sc2mod", "/sc2/mods/liberty.sc2mod", "/sc2/mods/swarm.sc2mod", "/sc2/mods/void.sc2mod", "/voidmulti", "/sc2/campaigns/liberty.sc2campaign",
                          "/sc2/campaigns/swarm.sc2campaign", "/sc2/campaigns/void.sc2campaign", "/verify", "/assets", "/egg", "/achievements", "/al", "/map"}) data.push_back(work + d);
