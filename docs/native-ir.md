# Native IR verifier foundation

This internal IR covers i32 constants, arithmetic and comparisons, direct calls, and explicit block terminators. Block zero is the entry. An instruction's result is numbered after function parameters and earlier instructions in its block. Parameters are available in all blocks. Other values are local to their defining block in this version. Block arguments or another explicit transport mechanism are needed before lowering values that cross branches.

Comparisons produce booleans for branches. Calls take up to six i32 arguments and produce i32. The verifier checks function and block structure, argument counts, value availability and types, and control-flow targets. It does not prove arithmetic safety or validate source-level semantics. Frontend lowering must enforce the subset and its overflow policy before generating these operations.

Next: introduce cross-block values as required by the first frontend lowering, add verifier fixtures, and lower checked scalar functions into this representation.
