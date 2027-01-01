# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
"""Run the standard library manual against the sources in the checkout."""


def examples(suite):
    def one(name):
        source, = suite.page("stdlib/" + name)
        return source

    suite.test(one("index"), output="3\n")
    suite.test(one("console/index"), output="ready\n")
    streams, warning = suite.page("stdlib/console/Output")
    suite.test(streams, output="ready\n", stderr="warning\n")
    suite.test(warning, stderr="warning\n")
    greeting = one("console/Input")
    for line, result in [("Ada\n", "Hello, Ada!"), (" \n", "Hello, guest!"), ("", "No input")]:
        suite.test(greeting, check=f'greeting() == "{result}"', stdin=line)
    suite.test(one("system/index"), output="1\n", diagnostic="C5000", status=7)
    suite.test(one("format/index"), check='progress(7, 0.125) == "7 samples at 12.50%"')
    suite.test(one("primitive/index"), check='startsWithLetter("é") && !startsWithLetter("")')
    parse, utf8 = suite.page("stdlib/strings/index")
    suite.test(parse, check='count("+37") == 37 && fitsByte("-128") && !fitsByte("128")')
    suite.test(utf8, check=r'roundTrip("A\0é")')
    suite.test(one("prelude/index"), check="3 : through(2, 3)")
    suite.test(one("numeric/index"), check='hexByte(42) == "2a"')
    suite.test(one("range/index"), check="3 : pages(3)")
    suite.test(one("values/index"),
               check="port(0, 443) == 443 && port(80, 443) == 80 && "
                     "port(null, null) == 8080 && port(null, 0) == 0")
    suite.test(one("memory/index"), status=9)
    divide, lookup, unit = suite.page("stdlib/results/index")
    suite.test(divide, output="21\n")
    suite.test(lookup, check="exists(1) == .Ok(true) && exists(0) == .Ok(false) && "
               "exists(-1) == .Err(LookupError.Unavailable)")
    suite.test(unit, check="answer(true) == .Ok(42) && answer(false) == .Err(AccessError.Denied)")
    suite.test(one("hash/index"), check='sameBytes("Cloth") && std::md5("abc")[0] == 0x90')
    suite.test(one("math/index"), check="band(-1) == -1 && band(19) == 1 && std::floor(3, 7) == 7")
    suite.test(one("random/index"), status=4)
    suite.test(one("time/index"), check='epoch() == "1970-1-1 0:0:0" && std::getDay(4).name == "Thursday"')
    suite.test(one("paths/index"),
               check='describe(std::pathOf(".")) == "directory" && describe(std::pathOf("")) == "lookup failed"')
    (suite.work / "sample.txt").write_text("Cloth", encoding="utf-8")
    load, remaining = suite.page("stdlib/files/index")
    suite.test(load, check='load("sample.txt") == "Cloth" && load("absent") == null')
    suite.test(remaining + """
pub fn<int> main() {
    def file := std::File::new("sample.txt");
    return 1 |remaining(file) != .Err(std::FileError.NotOpen) || file.open() != null|;
    return 2 |remaining(file) != .Ok(5) || remaining(file) != .Ok(0) || file.close() != null|;
    return 0;
}
""")
    suite.test(one("collections/List"), status=42)
    suite.test(one("collections/Map"), check="pendingScore()")
    suite.test(one("collections/Set"), check="acceptsOnce()")
    suite.test(one("collections/Queues"), status=38)
    suite.test(one("collections/Snapshot"), status=42)
    suite.test(one("collections/OwningList"), status=42)
    ownership, = suite.page("language/ownership/Collections")
    suite.test(ownership, output="3\n103\n2\n1\n")
