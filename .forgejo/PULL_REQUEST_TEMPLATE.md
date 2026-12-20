<!-- Open the PR as a draft if it is not yet ready for review. -->

## Summary
<!-- One-line description of the change. -->

## Related Issue
<!-- e.g. Closes #123 -->

## Type of Change

- [ ] Bug fix
- [ ] New feature
- [ ] Refactor
- [ ] Documentation only
- [ ] Build / CI / tooling

## Layer

- [ ] Kernel (`src/kernel/`)
- [ ] Drivers (`src/drivers/`)
- [ ] Modules (`src/modules/`)
- [ ] Interface (`src/interface/`)
- [ ] Build / CI / Docs (no source layer)

## Description and Rationale
<!-- What changed and why. Be specific, and explain design decisions and trade-offs. -->

## Testing
<!-- What was tested, how, and what was observed. -->

- [ ] Builds without warnings: `cmake --build build`
- [ ] Tested on Pico 2 W hardware
- [ ] Tested in an emulator or with host unit tests
- [ ] Not applicable (documentation or tooling change)

<details>
<summary>Test output</summary>

```
paste serial or test output here
```

</details>

## Impact
<!-- Leave blank if not applicable. -->

- RAM delta: ~___ bytes
- Flash delta: ~___ bytes
- Public API or behaviour changes (breaking?):

## Checklist

- [ ] Branch targets `dev`, not `main`
- [ ] No architecture violations: no layer bypasses the kernel, and no module or interface calls a driver directly
- [ ] SPDX and file header block on every new or modified `.c` and `.h`
- [ ] New or modified public functions have Doxygen headers (`@brief`, `@param`, `@return`)
- [ ] No debug output outside `#ifdef KERNEL_DEBUG`
- [ ] The PR is focused: one logical change
- [ ] Documentation is updated where behaviour or interfaces changed
- [ ] I have the right to submit this contribution under GPL-3.0-or-later ([Contributor Expectations](https://picokernel.codeberg.page/PicoDocs/contributor_expectations.html))
