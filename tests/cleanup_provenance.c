#include "borrow.h"
#include "parser.h"
#include "modules.h"
#include "sema.h"
#include <assert.h>

int main(void)
{
    Program program = {0};
    parse_program(
        "use std::mem;\n"
        "export fn consume(value: String) void = { value.free(); };\n"
        "export fn probe(p: *String, replace: bool) void = {\n"
        "    let _fresh = String::from(\"owned\");\n"
        "    let _alias: String = p[0usize];\n"
        "    let _copy = _alias;\n"
        "    let mut _conditional = String::new();\n"
        "    if (replace) { _conditional = p[1usize]; };\n"
        "    let _moved = _fresh;\n"
        "    let released = String::from(\"released\");\n"
        "    released.free();\n"
        "    let _empty = String::new();\n"
        "    let called = String::from(\"call\");\n"
        "    consume(called);\n"
        "    let stored = String::from(\"store\");\n"
        "    p[2usize] = stored;\n"
        "    let dropped = String::from(\"drop\");\n"
        "    mem::drop(dropped);\n"
        "};\nexport fn main() i32 = { return 0; };\n", "cleanup-provenance.zov", &program);
    const Decl *probe = program.decls.items[2];
    modules_load(&program, "cleanup-provenance.zov", NULL);
    sema_check(&program, 0);
    borrow_check(&program);
    const Block *body = probe->u.fn.body;
    assert(body->fallthrough_owner_count == 2);
    assert(body->fallthrough_owners[0] == body->stmts.items[8]);
    assert(body->fallthrough_owners[1] == body->stmts.items[5]);
    return 0;
}
