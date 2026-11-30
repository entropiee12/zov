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
        "    let exposed = String::from(\"exposed\");\n"
        "    if (replace) { let _raw = (&exposed) as *String; };\n"
        "    let _moved_exposed = exposed;\n"
        "};\n"
        "export fn loops(p: *String, count: i32, values: []i32) void = {\n"
        "    let mut _own = String::new();\n"
        "    while (count > 0) { _own = p[0usize]; break; };\n"
        "    let _range_owner = String::new();\n"
        "    for (let _i in 0..count) { continue; };\n"
        "    let _foreach_owner = String::new();\n"
        "    for (let _v in values) { let _fresh = String::new(); };\n"
        "    let _after = String::new();\n"
        "};\n"
        "export type Nope = !void;\n"
        "export fn result() (i32 | Nope) = { return Nope; };\n"
        "export fn propagate() (i32 | Nope) = {\n"
        "    let _owner = String::new();\n"
        "    let value = result()?;\n"
        "    return value;\n"
        "};\n"
        "export fn fallback() String = {\n"
        "    let _other = String::new();\n"
        "    let value = String::new();\n"
        "    let _ignored = result() orelse return value;\n"
        "    return value;\n"
        "};\n"
        "export fn loop_jumps(flag: bool) void = {\n"
        "    let _outer = String::new();\n"
        "    while (flag) {\n"
        "        let _inner = String::new();\n"
        "        let _first = result() orelse break;\n"
        "        let _second = result() orelse continue;\n"
        "    };\n"
        "};\nexport fn main() i32 = { return 0; };\n", "cleanup-provenance.zov", &program);
    const Decl *probe = program.decls.items[2];
    const Decl *loop_probe = program.decls.items[3];
    const Decl *propagate = program.decls.items[6];
    const Decl *fallback = program.decls.items[7];
    const Decl *loop_jumps = program.decls.items[8];
    modules_load(&program, "cleanup-provenance.zov", NULL);
    sema_check(&program, 0);
    borrow_check(&program);
    const Block *body = probe->u.fn.body;
    assert(body->fallthrough_owner_count == 2);
    assert(body->fallthrough_owners[0] == body->stmts.items[8]);
    assert(body->fallthrough_owners[1] == body->stmts.items[5]);
    const Block *loops = loop_probe->u.fn.body;
    assert(loops->fallthrough_owner_count == 1);
    assert(loops->fallthrough_owners[0] == loops->stmts.items[6]);
    assert(loops->stmts.items[5]->u.foreach.body->fallthrough_owner_count == 1);
    const Block *prop = propagate->u.fn.body;
    const Expr *try_expr = prop->stmts.items[1]->u.let.init;
    assert(try_expr->failure_owner_count == 1);
    assert(try_expr->failure_owners[0] == prop->stmts.items[0]);
    const Block *fall = fallback->u.fn.body;
    const Expr *orelse = fall->stmts.items[2]->u.let.init;
    assert(orelse->failure_owner_count == 1);
    assert(orelse->failure_owners[0] == fall->stmts.items[0]);
    const Block *inner = loop_jumps->u.fn.body->stmts.items[1]->u.whilee.body;
    for (size_t i = 1; i <= 2; ++i) {
        const Expr *jump = inner->stmts.items[i]->u.let.init;
        assert(jump->failure_owner_count == 1);
        assert(jump->failure_owners[0] == inner->stmts.items[0]);
    }
    return 0;
}
