#!/usr/bin/env python3
"""Breaks the loader on purpose, in a copy, and checks that the prover refuses each broken one. The form is that of ../whole/faults.py.

    load/faults.py [--from N] [BAZEL OPTIONS THAT GO BEFORE THE COMMAND]..

It uses the quick check (`load.dev`). Prove the crate itself first, by `bazel build //load`. The faults in `UNSEEN` are those which no
contract speaks of: they pass, and only the comparison of the filled tables finds them. Each is tried all the same, so that the list
stays true. A refusal says that the proof as it is written no longer goes through. For most faults the contract is then false, for some
the proof only names a fact that the broken code doesn't have. A few texts are there more than once: the first is the one that is broken.
"""
import pathlib, shutil, subprocess, sys

FAULTS = [
    ("nothing changed", None, None),
    # Names.
    ("two names of the same length are one", "        if texts[at + i] != text[i] {\n            return false;\n        }\n", ""),
    ("a name is found by its hash alone", "            if is_text(text, texts, name.at) {\n                return id;\n            }", "            return id;"),
    ("only the first name of a slot is looked at", "        id = name.next;", "        id = 0;"),
    ("a new name cuts off the others of its slot", "slot, next: slots[slot] };", "slot, next: 0 };"),
    ("a new name isn't in its slot", "    slots[slot] = id;\n", ""),
    ("a new name's text isn't kept", "    copy(text, texts, at);\n    let slot", "    let slot"),
    ("the next name's text goes over this one's", "    known.texts = at + text.len();\n", ""),
    ("the next name gets the same number", "    known.names = id + 1;\n", ""),
    ("the texts of names may end past their pool", " || text.len() > texts.len() - at {", " {"),
    ("a name more than the table holds", "|| id >= names.len() ||", "|| id > names.len() ||"),
    ("a slot keeps what it had", "        slots[i] = 0;\n", ""),
    # The start.
    ("the memory map keeps what it had", "        maps[g] = None;\n", ""),
    ("the frames keep what they had", "        frames[f] = Frame::Free;\n", ""),
    ("what is offered keeps what it had", "        offered[id] = Offer::Nobody;\n", ""),
    ("the bytes of the frames may be fewer than the frames", " || bytes.len() / 4096 != frames.len() ||", " ||"),
    ("the first module's map begins in module 0's", "kinds: 0, maps: 16, globals: 0", "kinds: 0, maps: 0, globals: 0"),
    ("a module is in a domain of its own", "    places[who] = Place::Domain(1);", "    places[who] = Place::Domain(name);"),
    ("a module is not in any domain yet", "    places[who] = Place::Domain(1);\n", ""),
    # One module.
    ("a module more than the tables hold", "    if who >= progs.len() {", "    if who > progs.len() {"),
    ("a file longer than what is left of the code", "    if len > code.len() - old.code ||", "    if len > code.len() ||"),
    ("the file goes to the front of the code", "    copy(file, code, at);\n", "    copy(file, code, 0);\n"),
    ("the functions are laid over the first module's", "&mut funcs[used.funcs..last],\n", "&mut funcs[0..b.funcs],\n"),
    ("the extern lines go over the first module's", "&mut externs[used.externs..]", "&mut externs[0..]"),
    ("the calls go over the first module's", "&mut sites[used.sites..]", "&mut sites[0..]"),
    ("the pieces of data go over the first module's", "&mut pieces[used.pieces..]", "&mut pieces[0..]"),
    ("a module that can't be laid is taken", "    if !is_laid {\n        return Added::NotLaid;\n    }\n", ""),
    ("the order of the calls isn't looked at", "    if !in_order(sites, used.sites, b.sites, file.len()) {\n        return Added::CallsOverlap;\n    }\n", ""),
    ("two calls may share bytes", "        floor = site.at + 4;", "        floor = site.at + 3;"),
    ("a call may be before the one ahead of it", " || site.at < floor {", " {"),
    ("a call may end past the file", "if len < 4 || site.at > len - 4 ||", "if len < 4 || site.at > len ||"),
    ("a call's name may end past the file", " || site.name.at > len - site.name.len ||", " ||"),
    ("a module may have all pages a map can name", "    if pg > memory::MOST {", "    if pg > memory::MOST + 1 {"),
    ("a module that may not grow gets less than it asks for", "    } else if most > pg {\n        most\n    } else {\n        pg\n    }", "    } else {\n        most\n    }"),
    ("a map longer than what is left", "    if map_len > maps.len() - old.maps ||", "    if map_len > maps.len() ||"),
    ("globals more than what is left", " || b.globals > globals.len() - old.globals {", " {"),
    ("the map is shorter than the module's pages", "    let map_len = room_to_grow(pg, most) * 16;", "    let map_len = room_to_grow(pg, most) * 8;"),
    ("two modules share a map", "maps: old.maps + map_len,", "maps: old.maps,"),
    ("the maps of two modules meet in one granule", "maps: old.maps + map_len,", "maps: old.maps + map_len - 1,"),
    ("two modules share globals", "globals: old.globals + b.globals, natives", "globals: old.globals, natives"),
    ("two modules share code", "mods: who + 1, code: old.code + len,", "mods: who + 1, code: old.code,"),
    ("two modules share functions", "funcs: old.funcs + b.funcs, hosts", "funcs: old.funcs, hosts"),
    ("two modules share calls", "sites: old.sites + b.sites, pieces", "sites: old.sites, pieces"),
    ("the module isn't counted", "mods: who + 1, code", "mods: who, code"),
    ("a module says its map is module 0's", "map_at: old.maps, map_len, is_native: false,", "map_at: 0, map_len, is_native: false,"),
    ("a module says its globals are the first", "globals_at: old.globals,\n", "globals_at: 0,\n"),
    ("a module says its functions are the first", "funcs_at: old.funcs, funcs_len: b.funcs, hosts_at: 0", "funcs_at: 0, funcs_len: b.funcs, hosts_at: 0"),
    ("a module says it has more code", "code_at: old.code, code_len: len,", "code_at: old.code, code_len: len + 1,"),
    ("a module is said to be native", "map_at: old.maps, map_len, is_native: false,", "map_at: old.maps, map_len, is_native: true,"),
    ("a module's pages aren't noted", "    pages[who] = pg;\n    bridges", "    bridges"),
    ("a module's number of pages is what the file says, also 0", "let pg = if wanted > 0 { wanted } else { 1 };", "let pg = wanted;"),
    # The bridge.
    ("the bridge begins at the data's end, however near the end of the memory", "    if end > top - 24576 && end <= base {", "    if end > top - 24576 {"),
    ("the bridge begins before the data's end", "        base = (end + 15) / 16 * 16;", "        base = end / 16 * 16;"),
    ("the bridge begins past the end of the memory", "    let mut base = top - 16384;", "    let mut base = top + 16;"),
    ("the bridge isn't noted", "    bridges[who] = bridge_for(pg, end);\n", ""),
    ("the last piece of data alone says where the data ends", "        if to + piece.len > end {\n            end = to + piece.len;\n        }", "        end = to + piece.len;"),
    ("data may end past the memory", "        if to > top || piece.len > top - to {", "        if to > top {"),
    # What is offered.
    ("the second module to offer a name gets it", "        _ => Offer::Several,\n    };", "        _ => Offer::One(i),\n    };"),
    ("the first module to offer a name keeps it", "        Offer::Nobody => Offer::One(i),\n        _ => Offer::Several,",
     "        Offer::Nobody => Offer::One(i),\n        Offer::One(first) => Offer::One(first),\n        _ => Offer::Several,"),
    ("a third module to offer a name gets it", "        Offer::Nobody => Offer::One(i),\n        _ => Offer::Several,",
     "        Offer::One(_) => Offer::Several,\n        _ => Offer::One(i),"),
    ("a name that is offered isn't noted", "    offered[name as usize] = match offered[name as usize] {\n        Offer::Nobody => Offer::One(i),\n        _ => Offer::Several,\n    };\n", ""),
    ("a function is offered under another name", "    functions[i] = Function { owner, name };", "    functions[i] = Function { owner, name: name / 2 };"),
    ("a function is offered as module 0's", "    functions[i] = Function { owner, name };", "    functions[i] = Function { owner: 0, name };"),
    ("another function is offered", "    numbers[i] = number;", "    numbers[i] = number / 2;"),
    ("a function offered more than the table holds", "    if i >= functions.len() ||", "    if i > functions.len() ||"),
    ("kinds more than what is left", "|| given > kinds.len() - first {", "|| given > kinds.len() {"),
    ("two functions share kinds", "    used.kinds = first + given;\n", ""),
    ("the kinds begin past the first number", "    kinds_at[i] = first;", "    kinds_at[i] = first + 1;"),
    ("the next function is offered in the same place", "    used.offers = i + 1;\n", ""),
    ("a function that takes more numbers than fit is offered", "id == 0 || f.params > 4294967295 {", "id == 0 {"),
    # The calls.
    ("a function's name is another function's", "        func_names[p.funcs_at + i] = id;", "        func_names[p.funcs_at] = id;"),
    ("a call's name is another call's", "        site_names[q.sites_at + s] = id;", "        site_names[q.sites_at] = id;"),
    ("the last call has no name", "    while s < q.sites_len {\n        let t = sites", "    while s + 1 < q.sites_len {\n        let t = sites"),
    ("a name that found no room is used", "        if id == 0 {\n            return false;\n        }\n        site_names", "        site_names"),
    ("what the table says of a name is believed", "        if names[first + i] == name {\n            return Some(i);\n        }", "        return Some(i);"),
    ("the table isn't filled with the module's functions", "    index(func_names, p.funcs_at, p.funcs_len, func_at);\n", ""),
    ("a call goes to the function after", "            Some(i) => put(code, at, i as u32),", "            Some(i) => put(code, at, i as u32 + 1),"),
    ("a call goes to function 0", "            Some(i) => put(code, at, i as u32),", "            Some(i) => put(code, at, i as u32 / 2),"),
    ("a call outside goes to the entry after", "                put(code, at, OUT + h as u32);", "                put(code, at, OUT + h as u32 + 1);"),
    ("a call outside is a call of its own function", "                put(code, at, OUT + h as u32);", "                put(code, at, h as u32);"),
    ("a call isn't patched", "                put(code, at, OUT + h as u32);\n", ""),
    ("a call is patched a byte too far", "        let at = p.code_at + sites[q.sites_at + s].at;", "        let at = p.code_at + sites[q.sites_at + s].at + 1;"),
    ("a call is patched in the first module", "        let at = p.code_at + sites[q.sites_at + s].at;", "        let at = sites[q.sites_at + s].at;"),
    ("two bytes of a call change places", "    bytes[at + 1] = (value / 256 % 256) as u8;\n    bytes[at + 2] = (value / 65536 % 256) as u8;",
     "    bytes[at + 2] = (value / 256 % 256) as u8;\n    bytes[at + 1] = (value / 65536 % 256) as u8;"),
    ("the last call isn't patched", "    while s < q.sites_len {\n        let at = p", "    while s + 1 < q.sites_len {\n        let at = p"),
    ("the list is searched from the first module's on", "at_of(host_names, first, h, host_at, name)", "at_of(host_names, 0, h, host_at, name)"),
    ("the list of another module is this one's", "hosts_at: first,\n        hosts_len: used.hosts - first,", "hosts_at: 0,\n        hosts_len: used.hosts - first,"),
    ("the list is one too long", "        hosts_len: used.hosts - first,", "        hosts_len: used.hosts - first + 1,"),
    ("the list isn't noted", "hosts_at: first,\n        hosts_len: used.hosts - first,", "hosts_at: p.hosts_at,\n        hosts_len: p.hosts_len,"),
    ("linking moves the module's globals", "hosts_len: used.hosts - first, globals_at: p.globals_at,", "hosts_len: used.hosts - first, globals_at: 0,"),
    ("linking moves the module's map", "globals_len: p.globals_len, map_at: p.map_at, map_len: p.map_len,\n        is_native: p", "globals_len: p.globals_len, map_at: 0, map_len: p.map_len,\n        is_native: p"),
    ("the entry carries another name", "    host_names[h] = name;", "    host_names[h] = name / 2;"),
    ("the entry carries no name", "    host_names[h] = name;\n", ""),
    ("the next entry goes over this one", "    used.hosts = h + 1;\n", ""),
    ("an entry more than the list holds", "    if h >= hosts.len() {", "    if h > hosts.len() {"),
    # The memory.
    ("the data goes into module 0", "        match write(who, pg,", "        match write(0, pg,"),
    ("the data goes through the map of module 0", "write(who, pg, &mut maps[p.map_at..end]", "write(who, pg, &mut maps[0..p.map_len]"),
    ("module 1 isn't linked", "    let mut who = 1usize;\n    while who < used.mods {\n        if !name_calls", "    let mut who = 2usize;\n    while who < used.mods {\n        if !name_calls"),
    ("the functions of one name aren't chained", "    if !chain(&functions[..used.offers], firsts, nexts) {\n        return None;\n    }\n", ""),
    ("it goes on when they can't be chained", "    if !chain(&functions[..used.offers], firsts, nexts) {\n        return None;\n    }\n", "    chain(&functions[..used.offers], firsts, nexts);\n"),
    ("only the native module's functions are chained", "if !chain(&functions[..used.offers]", "if !chain(&functions[..1]"),
    ("the bridges' marks aren't set", "    rest(&bridges[..mods], &mut marks[..mods]);\n", ""),
    # What the globals and the memory hold at first.
    ("the globals keep what was there", "    first_values(&code[old.code..old.code + len], b.globals_at, globals, old.globals, b.globals);\n", ""),
    ("nothing is copied of a piece of data", "&code[from..from + piece.len]", "&code[from..from]"),
    ("the data is that of the first module", "        let from = p.code_at + piece.at;", "        let from = piece.at;"),
    ("the data goes a byte too far", "bytes, piece.to as usize, &code", "bytes, piece.to as usize + 1, &code"),
    ("the last caller's line sets the kinds", "        if rank(now) != 0 && rank(now) != rank(kind) {\n            is_other = true;\n        } else if", "        if"),
    ("what a function gives is what it takes", "    shapes[i] = Shape { params, returns, writes: false };", "    shapes[i] = Shape { params, returns: true, writes: false };"),
    ("a function that isn't exported is offered", "        if f.is_exported {", "        {"),
    ("an exported function isn't offered", "        if f.is_exported {", "        if f.is_exported && i > 0 {"),
    ("the module has another name", "    modules[who] = Module { name, state", "    modules[who] = Module { name: 0, state"),
    ("a module may make no call", "level: Level::Open, budget: 0", "level: Level::Hard, budget: 0"),
    ("the first values are read from the first module's bytes", "first_values(&code[old.code..old.code + len],", "first_values(&code[0..len],"),
    ("the first values go over those of the first module", "globals, old.globals, b.globals);", "globals, 0, b.globals);"),
    ("the last global gets no value", "globals, old.globals, b.globals);", "globals, old.globals, if b.globals > 0 { b.globals - 1 } else { 0 });"),
    ("the first piece of data isn't placed", "    let mut i = 0usize;\n    while i < q.pieces_len {", "    let mut i = 1usize;\n    while i < q.pieces_len {"),
    ("the last piece of data isn't placed", "while i < q.pieces_len {", "while i + 1 < q.pieces_len {"),
    ("a piece without room is passed over", "            Wrote::Done => {}\n            _ => return false,", "            _ => {}"),
    ("the data of module 1 isn't placed", "    let mut who = 1usize;\n    while who < used.mods {\n        if !place_data", "    let mut who = 2usize;\n    while who < used.mods {\n        if !place_data"),
    ("a function is offered with the number of the first", "match offer(who, id, i,", "match offer(who, id, 0,"),
    ("a function without a result is offered as one with it", "f.params as u32, f.returns, functions", "f.params as u32, true, functions"),
    ("a module that can't offer all goes on without the rest", "                None => return false,\n            }\n        }\n        i += 1;", "                None => return true,\n            }\n        }\n        i += 1;"),
    # Taking a module out while calls are open.
    ("a module that is running is taken out", "    if p.is_native || is_running(acts, n, who) {\n", "    if p.is_native {\n"),
    ("the native module is taken out", "    if who == 0 || who >= used.mods {\n        return false;\n    }\n    let p = progs[who];", "    if who >= used.mods {\n        return false;\n    }\n    let p = progs[who];"),
    ("a module that is gone still offers its functions", "            functions[i] = Function { owner: 0, name: 0 };\n", ""),
    ("every module's functions are withdrawn", "        if functions[i].owner == who {\n            functions[i] =", "        if functions[i].owner != 0 {\n            functions[i] ="),
    ("the last function isn't looked at", "    while i < n {\n        if functions[i].owner == who {\n            functions[i] =", "    while i + 1 < n {\n        if functions[i].owner == who {\n            functions[i] ="),
    ("the memory of a module that is gone stays its own", "    release(who, &mut maps[p.map_at..end], frames);\n", ""),
    ("the memory of another module is given back", "    release(who, &mut maps[p.map_at..end], frames);", "    release(who - 1, &mut maps[p.map_at..end], frames);"),
    ("the slot of a module that is gone isn't free", "    modules[who] = Module { name: 0, state: State::Free, clamp: Clamp { level: Level::Open, budget: 0 }, pending: 0 };\n    // The", "    // The"),
    ("a module that is there is dropped from the end", "        if !is_free(modules[last].state) || progs[last]", "        if progs[last]"),
    ("a native module at the end is dropped", " || progs[last].is_native || is_running(acts, n, last)", " || is_running(acts, n, last)"),
    ("a module that is running is dropped from the end", " || progs[last].is_native || is_running(acts, n, last)", " || progs[last].is_native"),
    ("a module in whose name a call is open is dropped from the end", " || is_caller(path, depth, last)\n", "\n"),
    ("a module that has functions is dropped from the end", "            || has_any(functions, old.offers, last)\n", ""),
    ("module 0 is dropped from the end", "    while mods > 1 {", "    while mods > 0 {"),
    ("the end of the pools is that of the last module but one", "    let to = reach(progs, parts, mods, old);", "    let to = reach(progs, parts, mods - 1, old);"),
    ("the end of the pools is that of the last module looked at", "code: more(to.code, p.code_at + p.code_len),", "code: p.code_at + p.code_len,"),
    ("the lists of host functions aren't counted", "            hosts: more(to.hosts, p.hosts_at + p.hosts_len),", "            hosts: to.hosts,"),
    ("a function of a module is dropped from the end", "        if last.owner != 0 || is_asked(", "        if is_asked("),
    ("a native function that a module asks for is dropped", " || is_asked(host_names, to.hosts, last.name) ||", " ||"),
    ("a native function that is running is dropped", " || is_called(acts, n, offers - 1) {", " {"),
    ("the kinds of the last function are given out again", "    let to_kinds = reach_kinds(shapes, kinds_at, offers, old.kinds);", "    let to_kinds = reach_kinds(shapes, kinds_at, if offers > 0 { offers - 1 } else { 0 }, old.kinds);"),
    ("who offers a name isn't counted again", "    offer_again(functions, offers, offered);\n", ""),
    ("a name that two offer is offered by one", "                Offer::Nobody => Offer::One(i),\n                _ => Offer::Several,\n            };\n        }\n        i += 1;\n    }\n}\n\n/// Module `who` offers nothing", "                _ => Offer::One(i),\n            };\n        }\n        i += 1;\n    }\n}\n\n/// Module `who` offers nothing"),
    ("the chains of the names stay as they were", "    chain(&functions[..offers], firsts, nexts);\n", ""),
    ("not all calls are looked at", "        if acts[k].to == i {\n            return true;\n        }\n        k += 1;", "        if acts[k].to == i {\n            return k > 0;\n        }\n        k += 1;"),
    # One more module while calls are open.
    ("a new module's map keeps what it had", "        maps[at + i] = None;\n", ""),
    ("the bridge of a new module isn't free", "    marks[who] = bridges[who].base;\n", ""),
    ("a function that is running changes hands", "                if is_called(acts, n, there) {\n                    return false;\n                }\n", ""),
    ("a function of another module changes hands", "            if functions[there].owner == 0 {\n                if is_own", "            {\n                if is_own"),
    ("a function that changes hands loses its name", "    functions[i] = Function { owner, name };\n    shapes[i] = Shape { params, returns, writes: false };\n    numbers[i] = number;\n    kinds_at[i] = first;\n    let mut k = 0usize;\n    while k < given {\n        kinds[first + k] = Kind::Plain;\n        k += 1;\n    }\n    used.kinds = first + given;\n    true", "    functions[i] = Function { owner, name: 0 };\n    shapes[i] = Shape { params, returns, writes: false };\n    numbers[i] = number;\n    kinds_at[i] = first;\n    let mut k = 0usize;\n    while k < given {\n        kinds[first + k] = Kind::Plain;\n        k += 1;\n    }\n    used.kinds = first + given;\n    true"),
    ("two functions share their kinds", "    used.kinds = first + given;\n    true", "    true"),
    ("a module whose data has no room is there", "        return Joined::NoFrames;", "        return Joined::In;"),
    ("a module whose calls can't be linked is there", "        why => return Joined::NotLinked(why),", "        _ => return Joined::In,"),
    ("the names go into the chains before the module is there", "    chain(&functions[..used.offers], firsts, nexts);\n    if let Joined::In", "    if let Joined::In"),
    ("a module that can't join stays", "    if let Joined::In = joined {\n        return joined;\n    }\n", "    if who < usize::MAX {\n        return joined;\n    }\n"),
]

UNSEEN = [
    ("a function of module 0 for a name that nobody offers gives nothing", "params, true, functions", "params, false, functions"),
    # All of it.
    ("the bridge is never larger than 16 KB", "    if end > top - 24576 && end <= base {", "    if end > top - 8192 && end <= base {"),
    ("a refused module's numbers aren't said", "            _ => return Linked::Unknown(name),", "            _ => return Linked::Unknown(0),"),
    ("a buffer is said to be a text", "        Kind::Bytes\n    } else if", "        Kind::Text\n    } else if"),
    ("a native function's kind of answer is lost when names are read again", "                            set_kinds(line, kinds, kinds_at[i], shapes[i].params as usize);\n                        }\n                    }\n                }\n                e += 1;", "                        }\n                    }\n                }\n                e += 1;"),
    ("a new module's function takes the place of the kernel's own", "                if is_own(is_real, numbers[there]) {\n                    continue;\n                }\n", ""),
    ("the numbers of native functions are counted one short", "            to = more(to, numbers[i] + 1);", "            to = more(to, numbers[i]);"),
]


def main():
    options = sys.argv[1:]
    start = 0
    if options[:1] == ["--from"]:
        start, options = int(options[1]), options[2:]
    kernel = pathlib.Path(__file__).resolve().parent.parent
    copy = kernel / "load_broken"
    bad = 0
    faults = [(*fault, fault[1] is None) for fault in FAULTS] + [(*fault, True) for fault in UNSEEN]
    original = (kernel / "load/src/lib.rt").read_text()
    for name, old, _, _ in faults:
        assert old is None or original.count(old) in (1, 2, 3), (name, original.count(old))
    try:
        for number, (name, old, new, passes) in enumerate(faults[start:], start):
            shutil.rmtree(copy, ignore_errors=True)
            shutil.copytree(kernel / "load", copy)
            if old is not None:
                (copy / "src/lib.rt").write_text(original.replace(old, new, 1))
            run = subprocess.run(["bazel", *options, "run", "--jobs=1", "//load_broken:load.dev"], cwd=kernel, capture_output=True, text=True)
            output = run.stdout + run.stderr
            passed, refused = "load passes its trial" in output, "found " in output and " error" in output
            assert passed != refused, output[-3000:]
            good = passed == passes
            bad += not good
            first = next((line for line in output.splitlines() if line.startswith("error")), "")
            print(number, "ok    " if good else "WRONG ", "passes " if passed else "refused", name, "|", first[:110], flush=True)
    finally:
        shutil.rmtree(copy, ignore_errors=True)
    print(len(faults) - start - bad, "as they should be,", bad, "not")
    return bad > 0


if __name__ == "__main__":
    sys.exit(main())
