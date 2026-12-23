#!/usr/bin/env python3
"""Breaks the loop on purpose, in a copy, and checks that the prover refuses each broken one. The form is that of ../break.py.

    whole/faults.py [BAZEL OPTIONS THAT GO BEFORE THE COMMAND]..

It uses the quick check (`whole.dev`). Prove the crate itself first, by `bazel build //whole`.
"""
import pathlib, shutil, subprocess, sys

STOP = "stop(path, depth, n, bridges, used);\n            Turn::Trapped(trap)\n        }\n        Exit::Done"
FAULTS = [
    ("nothing changed", None, None),
    # The gate.
    ("a provider begins without the routing",
     "        Asked::Stop(refusal) => {\n            stop(path, depth, n, bridges, used);\n            Turn::Stopped(refusal)\n        }",
     "        Asked::Stop(_) => {\n            match launch(funcs, progs, stack, calls, locals, acts, n, 0, 0, 0, top.sb, 0, top.cb + top.cd, top.lb) {\n"
     "                None => Turn::Go,\n                Some(_) => Turn::Paused,\n            }\n        }"),
    ("a refused call begins a provider all the same",
     "            Turn::Go\n        }\n        Asked::Stop(refusal)",
     "            match launch(funcs, progs, stack, calls, locals, acts, n, 0, 0, 0, top.sb, 0, top.cb + top.cd, top.lb) {\n"
     "                None => Turn::Go,\n                Some(_) => Turn::Paused,\n            }\n        }\n        Asked::Stop(refusal)"),
    ("another function begins than the one routed", "n, function.owner, number, i, begin", "n, function.owner, number / 2, i, begin"),
    ("the function begins in another module than its own", "n, function.owner, number, i, begin", "n, top.who, number, i, begin"),
    ("the function begins in module 0", "n, function.owner, number, i, begin", "n, 0, number, i, begin"),
    ("it is noted as another function", "n, function.owner, number, i, begin", "n, function.owner, number, i / 2, begin"),
    ("the call is asked as another module", "second, path, depth, top.who,\n    );", "second, path, depth, 0,\n    );"),
    ("another module's names are asked for", "&names[first..last], h, &mut stack[sb..]", "&names[0..p.hosts_len], h, &mut stack[sb..]"),
    ("what was asked for isn't noted", "lb: top.lb, h,\n", "lb: top.lb, h: top.h,\n"),
    ("the interpreter begins another function than the one noted", "enter(func, &funcs[first..last]", "enter(func / 2, &funcs[first..last]"),
    ("the interpreter begins function 0", "enter(func, &funcs[first..last]", "enter(0, &funcs[first..last]"),
    ("a call that isn't open is closed", "    answer(&hosts[first..last], caller.h", "    *depth = 0;\n    answer(&hosts[first..last], caller.h"),
    ("the first function begins while another runs", "if *n != 0 || depth != 0 {", "if depth != 0 {"),
    ("the first function begins while calls are open", "if *n != 0 || depth != 0 {", "if *n != 0 {"),
    # Memory.
    ("the provider runs under the number of module 0", "&hosts[p.hosts_at..hosts_end], top.who, &mut pg", "&hosts[p.hosts_at..hosts_end], 0, &mut pg"),
    ("a module runs on the map of another", "&mut maps[p.map_at..map_end]", "&mut maps[0..p.map_len]"),
    ("a module runs on the globals of another", "&mut globals[p.globals_at..globals_end]", "&mut globals[0..p.globals_len]"),
    ("its pages are noted for module 0", "    pages[top.who] = pg;", "    pages[0] = pg;"),
    ("its pages are those of module 0", "let mut pg = pages[top.who];", "let mut pg = pages[0];"),
    ("its pages aren't noted", "    pages[top.who] = pg;\n", ""),
    ("it runs with another module's functions", "&funcs[p.funcs_at..funcs_end],\n", "&funcs[0..p.funcs_len],\n"),
    # The activations.
    ("the answer goes to the first activation", "    let caller = acts[*n - 1];", "    let caller = acts[0];"),
    ("the answer is for another function than the one asked", "&hosts[first..last], caller.h, &mut stack[sb..]", "&hosts[first..last], 0, &mut stack[sb..]"),
    ("the answer goes to the bottom of the stack", "caller.h, &mut stack[sb..], &mut sp, value", "caller.h, &mut stack[0..], &mut sp, value"),
    ("an activation that is done stays", "    *n -= 1;\n    let done", "    let done"),
    ("the first function is done, and stays", "        *n = 0;\n        rest(bridges, used);", "        rest(bridges, used);"),
    ("a trap leaves the calls open", STOP, "*n = 0;\n            Turn::Trapped(trap)\n        }\n        Exit::Done"),
    ("a trap leaves everything as it is", STOP, "Turn::Trapped(trap)\n        }\n        Exit::Done"),
    ("a provider that can't begin leaves the calls open",
     "                        Some(trap) => {\n                            stop(path, depth, n, bridges, used);\n                            Turn::Trapped(trap)",
     "                        Some(trap) => {\n                            *n = 0;\n                            Turn::Trapped(trap)"),
    ("a call that can't go leaves the caller running", "            stop(path, depth, n, bridges, used);\n            Turn::Stopped(refusal)", "            Turn::Stopped(refusal)"),
    ("closing all calls closes one", "    while *depth > 0 {\n        finish", "    if *depth > 0 {\n        finish"),
    ("the provider's numbers are past the caller's stack", "let begin = top.sb + top.sp - given;", "let begin = top.sb + top.sp;"),
    ("the provider's open functions begin in the caller's", "given, top.cb + top.cd,\n", "given, top.cb,\n"),
    ("the provider's locals begin past what the caller uses", "top.lb + taken,\n", "top.lb + taken + 1,\n"),
    ("the newest activation gets all open functions", "&mut calls[top.cb..], &mut cd,", "&mut calls[0..], &mut cd,"),
    ("the provider's blocks begin in the caller's", "&mut areas[top.cb * 32..]", "&mut areas[top.cb..]"),
    ("the newest activation gets all blocks", "&mut areas[top.cb * 32..]", "&mut areas[0..]"),
    ("it gets the whole stack", "        &mut stack[top.sb..], &mut sp,", "        &mut stack[0..], &mut sp,"),
    ("one activation too many", "\n    if *n >= acts.len() {", "\n    if *n > acts.len() {"),
    ("a module that isn't there begins", "    if who >= progs.len() {\n        return Some(Trap::BadFunction);\n    }\n", ""),
    # The bridge.
    ("the texts are carried into module 0", "stage, top.who, function.owner,\n", "stage, top.who, 0,\n"),
    ("the texts are read out of module 0", "stage, top.who, function.owner,\n", "stage, 0, function.owner,\n"),
    ("the copy goes into the caller's memory", "match write(to, pg, &mut maps[q.map_at..to_end]", "match write(from, pg, &mut maps[q.map_at..to_end]"),
    ("the copy goes through the map of module 0", "match write(to, pg, &mut maps[q.map_at..to_end]", "match write(to, pg, &mut maps[0..q.map_len]"),
    ("the copy goes below the bridge", "frames, bytes, start, &stage[0..job.total])", "frames, bytes, 0, &stage[0..job.total])"),
    ("the copy may end past the bridge", "start > b.top || job.total > b.top - start {", "start > b.top {"),
    ("what is free in the bridge isn't moved up", "            used[to] = start + job.total;\n", ""),
    ("the next call's texts go where this one's are", "            used[to] = start + job.total;\n", "            used[to] = start;\n"),
    ("texts are carried when the routing said Stop",
     "        Asked::Stop(refusal) => {\n",
     "        Asked::Stop(refusal) => {\n            carry(progs, bridges, &kinds[0..0], pages, maps, frames, bytes, used, &mut stack[0..0], &mut pieces[0..4], stage, top.who, 0);\n"),
    ("a module's bytes change when the routing said Stop", "        Asked::Stop(refusal) => {\n", "        Asked::Stop(refusal) => {\n            bytes[0] = 255;\n"),
    ("the bridge refuses, and the call stays open", "                    finish(path, depth);\n", ""),
    ("the bridge refuses, and the provider begins all the same",
     "                    finish(path, depth);\n                    settle(host, &mut stack[sb..], &mut sp, REFUSED);\n",
     "                    launch(funcs, progs, stack, calls, locals, acts, n, function.owner, number, i, begin, given, top.cb + top.cd, top.lb + taken);\n"),
    ("what the call carried isn't noted", "                    jobs[*n] = job;\n", ""),
    ("its pieces are noted where the first call's are", "&mut pieces[slot..slot + 4], stage, top.who", "&mut pieces[0..4], stage, top.who"),
    ("the room is given back from the first call's pieces", "&pieces[slot..slot + 4], stage, jobs[*n]", "&pieces[0..4], stage, jobs[*n]"),
    ("the room is given back as the first call noted it", "&pieces[slot..slot + 4], stage, jobs[*n]", "&pieces[slot..slot + 4], stage, jobs[0]"),
    ("the room is given back to the provider", "jobs[*n], done.who, caller.who);", "jobs[*n], done.who, done.who);"),
    ("the room is given back to module 0", "jobs[*n], done.who, caller.who);", "jobs[*n], done.who, 0);"),
    ("the room is written through the map of module 0", "    give(to, pages[to], &mut maps[p.map_at..to_end]", "    give(to, pages[to], &mut maps[0..p.map_len]"),
    ("the room is written in the provider's memory", "    give(to, pages[to], &mut maps[p.map_at..to_end]", "    give(from, pages[to], &mut maps[p.map_at..to_end]"),
    ("a bridge starts again while a call into its module is open", "    if !is_running(acts, *n, done.who) {\n", "    {\n"),
    ("a bridge never starts again", "            used[done.who] = bridges[done.who].base;\n", ""),
    ("a bridge starts again in its middle", "            used[done.who] = bridges[done.who].base;\n", "            used[done.who] = bridges[done.who].base + 1;\n"),
    ("the last call is done, and the bridges stay as they are", "        *n = 0;\n        rest(bridges, used);\n", "        *n = 0;\n"),
    ("a trap leaves the bridges as they are", "        finish(path, depth);\n    }\n    rest(bridges, used);\n", "        finish(path, depth);\n    }\n"),
    ("only the first bridge starts again", "    while m < used.len() {", "    if m < used.len() {"),
    # The steps.
    ("a turn takes no step", "    *left -= 1;\n", ""),
    ("out of steps, and it goes on", "    if *left == 0 {\n        return Turn::Paused;\n    }\n    *left -= 1;", "    if *left > 0 {\n        *left -= 1;\n    }"),
    ("the loop goes on after the end", "            other => return other,", "            Turn::Paused => {}\n            other => return other,"),
]

if __name__ == "__main__":
    kernel = pathlib.Path(__file__).resolve().parent.parent
    copy = kernel / "whole_broken"
    bad = 0
    try:
        for name, old, new in FAULTS:
            shutil.rmtree(copy, ignore_errors=True)
            shutil.copytree(kernel / "whole", copy)
            source = copy / "src/lib.rt"
            text = source.read_text()
            if old is not None:
                assert text.count(old) == 1, (name, text.count(old))
                source.write_text(text.replace(old, new))
            run = subprocess.run(["bazel", *sys.argv[1:], "run", "//whole_broken:whole.dev"], cwd=kernel, capture_output=True, text=True)
            output = run.stdout + run.stderr
            passed, refused = "whole passes its trial" in output, "found " in output and " error" in output
            assert passed != refused, output[-3000:]
            good = passed == (old is None)
            bad += not good
            first = next((line for line in output.splitlines() if line.startswith("error")), "")
            print("ok    " if good else "WRONG ", "passes " if passed else "refused", name, "|", first[:110], flush=True)
    finally:
        shutil.rmtree(copy, ignore_errors=True)
    print(len(FAULTS) - bad, "as they should be,", bad, "not")
    sys.exit(bad > 0)
