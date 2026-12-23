#!/usr/bin/env python3
"""Planted faults for the reader of built modules, in the form of ../break.py: (what it is, the text in src/lib.rt, what replaces it).

    built/faults.py [BAZEL OPTIONS THAT GO BEFORE THE COMMAND]..

Run as a program, it breaks a copy of the crate in each way, as break.py does, and checks that the prover refuses each broken one.
"""
import pathlib, shutil, subprocess, sys

FAULTS = [
    ("nothing changed", None, None),
    ("a number is read with 3 bytes left", "if bytes.len() - *at < 4 {", "if bytes.len() - *at < 3 {"),
    ("a number takes 5 bytes", "    *at += 4;\n    Some(value)", "    *at += 5;\n    Some(value)"),
    ("a text's length is held against all the bytes, not those left",
     "    if n > bytes.len() - *at {\n        return None;\n    }\n    let start = *at;\n    let mut k = 0usize;\n    while k < n {\n        if bytes[start + k] == 0 {",
     "    if n > bytes.len() {\n        return None;\n    }\n    let start = *at;\n    let mut k = 0usize;\n    while k < n {\n        if bytes[start + k] == 0 {"),
    ("a text may have a 0 inside", "        if bytes[start + k] == 0 {\n            return None;\n        }\n", ""),
    ("the last byte of a text isn't looked at", "    while k < n {\n        if bytes[start + k] == 0 {", "    while k + 1 < n {\n        if bytes[start + k] == 0 {"),
    ("a text ends one byte late", "    Some(Text { at: start, len: n, is_there: true })", "    Some(Text { at: start, len: n + 1, is_there: true })"),
    ("a text begins one byte early", "    Some(Text { at: start, len: n, is_there: true })", "    Some(Text { at: start - 1, len: n, is_there: true })"),
    ("a name may be missing", "    if !found.is_there {\n        return None;\n    }\n", ""),
    ("a count is believed", "    if n > (bytes.len() - *at) / each {\n        return None;\n    }\n", ""),
    ("a count is held against bytes, not things", "if n > (bytes.len() - *at) / each {", "if n > bytes.len() - *at {"),
    ("a type may be 5", "if bytes[start + k] > 4 {", "if bytes[start + k] > 5 {"),
    ("the types' length is believed", "    if n > bytes.len() - *at {\n        return false;\n    }\n", ""),
    ("the third letter of a mark isn't compared", " && bytes[at + 2] == 87", ""),
    ("more externs than the table holds", "    if n > externs.len() {\n        return None;\n    }\n", ""),
    ("an extern may take 33 numbers", "if ret > 4 || params > 32 {", "if ret > 4 || params > 33 {"),
    ("an extern's type may be anything", "if ret > 4 || params > 32 {", "if params > 32 {"),
    ("every extern goes to entry 0", "externs[i] = Extern {", "externs[0] = Extern {"),
    ("a function's return type may be anything", "if ret > 4 || returns > 1 || params > rest || locals > rest {", "if returns > 1 || params > rest || locals > rest {"),
    ("the locals' types aren't looked at", "    if !types(bytes, at, locals) {\n        return None;\n    }\n", "    if locals > bytes.len() - *at {\n        return None;\n    }\n    *at += locals;\n"),
    ("the code's length is believed", "    if code_len > bytes.len() - *at {\n        return None;\n    }\n", ""),
    ("the code's length is held against all the bytes", "if code_len > bytes.len() - *at {", "if code_len > bytes.len() {"),
    ("more call sites than the table has left", "    if n > sites.len() - first {\n        return None;\n    }\n", ""),
    ("the sites of the functions before are forgotten", "if n > sites.len() - first {", "if n > sites.len() {"),
    ("a call site may end outside its code", "if code_len < 4 || offset > code_len - 4 {", "if code_len < 4 || offset > code_len {"),
    ("a call site in code of under 4 bytes", "if code_len < 4 || offset > code_len - 4 {", "if offset > code_len - 4 {"),
    ("a call site's place isn't checked", "        if code_len < 4 || offset > code_len - 4 {\n            return None;\n        }\n", ""),
    ("a call site is put over another function's", "sites[first + j] = Site {", "sites[j] = Site {"),
    ("a call site's place is counted from the start of the bytes", "Site { at: code_at + offset, name: target }", "Site { at: offset, name: target }"),
    ("the sites taken aren't counted", "    *total = first + n;\n", ""),
    ("a function says it has one more site", "first_site: first,\n        sites: n,", "first_site: first,\n        sites: n + 1,"),
    ("a function's code is said to begin one byte late", "returns: returns == 1, ret, types_at, code_at, code_len,", "returns: returns == 1, ret, types_at, code_at: code_at + 1, code_len,"),
    ("more functions than the table holds", "    if n > funcs.len() {\n        return None;\n    }\n", ""),
    ("every function goes to entry 0", "funcs[i] = func;", "funcs[0] = func;"),
    ("a piece's length is believed", "        if len > bytes.len() - *at {\n            return None;\n        }\n", ""),
    ("a piece is said to begin after itself", "        pieces[i] = Piece { to, at: *at, len };\n        *at += len;", "        *at += len;\n        pieces[i] = Piece { to, at: *at, len };"),
    ("more pieces than the table holds", "    if n > pieces.len() {\n        return None;\n    }\n", ""),
    ("bytes of any length are taken", "if n < 8 || n > MOST {", "if n < 8 {"),
    ("under 8 bytes are taken", "if n < 8 || n > MOST {", "if n > MOST {"),
    ("the first mark isn't looked at", "    if !is_mark(bytes, 0, 49) {\n        return None;\n    }\n", ""),
    ("memory may be a negative number", "    if memory > 2147483647 {\n        return None;\n    }\n", ""),
    ("the globals are stepped over as 8 bytes each", "at += globals * 4;", "at += globals * 8;"),
    ("bytes may follow the end mark", "if n - at != 4 {", "if n - at < 4 {"),
    ("the end mark may be cut short", "if n - at != 4 {", "if n - at > 4 {"),
    ("the end mark isn't looked at", "    if !is_mark(bytes, at, 69) {\n        return None;\n    }\n", ""),
    ("the end mark may be `NBW1`", "if !is_mark(bytes, at, 69) {", "if !is_mark(bytes, at, 49) {"),
    ("one more function is said to be there", "externs: externs_n, funcs: funcs_n,", "externs: externs_n, funcs: funcs_n + 1,"),
    ("one more site is said to be there", "sites: total, globals,", "sites: total + 1, globals,"),
    ("one more global is said to be there", "sites: total, globals,", "sites: total, globals: globals + 1,"),
    ("the machine's table may be shorter", "if out.len() != funcs.len() || bytes.len() >= 4294967295 {", "if out.len() > funcs.len() || bytes.len() >= 4294967295 {"),
    ("the machine gets code of any length", "if out.len() != funcs.len() || bytes.len() >= 4294967295 {", "if out.len() != funcs.len() {"),
    ("the machine's function is one byte longer", "out[i] = Func { start, len: func.code_len,", "out[i] = Func { start, len: func.code_len + 1,"),
    ("the machine's function takes the locals as numbers", "params: func.params, locals: func.locals,", "params: func.locals, locals: func.params,"),
    ("the last function isn't given to the machine", "while i < funcs.len() {", "while i + 1 < funcs.len() {"),
]

if __name__ == "__main__":
    kernel = pathlib.Path(__file__).resolve().parent.parent
    copy = kernel / "built_broken"
    bad = 0
    try:
        for name, old, new in FAULTS:
            shutil.rmtree(copy, ignore_errors=True)
            shutil.copytree(kernel / "built", copy)
            source = copy / "src/lib.rt"
            text = source.read_text()
            if old is not None:
                assert text.count(old) == 1, (name, text.count(old))
                source.write_text(text.replace(old, new))
            run = subprocess.run(["bazel", *sys.argv[1:], "run", "//built_broken:built.dev"], cwd=kernel, capture_output=True, text=True)
            output = run.stdout + run.stderr
            passed, refused = "built passes its trial" in output, "found " in output and " error" in output
            assert passed != refused, output[-3000:]
            good = passed == (old is None)
            bad += not good
            first = next((line for line in output.splitlines() if line.startswith("error")), "")
            print("ok    " if good else "WRONG ", "passes " if passed else "refused", name, "|", first[:110], flush=True)
    finally:
        shutil.rmtree(copy, ignore_errors=True)
    print(len(FAULTS) - bad, "as they should be,", bad, "not")
    sys.exit(bad > 0)
