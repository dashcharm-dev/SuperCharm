# SuperCharm Agent Guide

SuperCharm is a clean-room C++17 reconstruction and optimization of the
AllSing / Dashichang singing synthesis backend. Insight7 is the required
array/GPU layer. The executable is backend-only; the editor UI lives in the
separate `SuperCharm-Frontend` repository.

## Branches and builds

- `original`: faithful behavior and format baseline.
- `main`: optimized backend with compact on-demand timbre parameters instead
  of disk acceleration-matrix caches.
- Keep C++ warning-free under the project's `/W4 /permissive-` (MSVC) or
  `-Wall -Wextra -Wpedantic` settings.
- Follow `.clang-format` and the pre-commit lint stack pinned in
  `.pre-commit-config.yaml`.

## Error messages

Error messages are part of the UX. Apply these rules to runtime errors,
validation failures, CLI errors, and file-format errors:

1. **Never expose numeric type/enum codes as the value.** Report the actual
   value using a human-readable name or string.
2. **For unsupported values, state both sides:** what was received and what is
   supported. Example:
   `unsupported coefficient dtype "float16"; supported dtypes: float32, float64`
   instead of `unsupported dtype` or `unsupported dtype 3`.
3. **Include useful context:** file path, field name, array index, parameter
   name, or expected invariant when it helps the user locate the problem.
4. **Prefer concrete expectations:** show dimensions/values that failed
   (for example `block_width=250 does not divide cols=1001`) rather than only
   "invalid format".
5. **Keep messages actionable:** tell the user what is accepted or how to fix
   the input without leaking internal implementation jargon.

Apply this standard to new code and improve older messages when touching
related code.
