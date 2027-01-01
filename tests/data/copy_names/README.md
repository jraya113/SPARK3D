# Names of copied parts, before and after

The same made-up assembly, exported as STEP and as 3MF. Only the names of the copies and the time in the file differ.

- `before`: as SPARK3D up to v0.8.0-review.14 names them. It was written with the newer code with that one change taken out, not with the old release.
- `after`: as v0.8.0-review.15 names them.

| Part | before | after |
| --- | --- | --- |
| Placed by hand | `Base Plate:1`, `Coupler:1`, `Bulkhead:1`, `Spacer:1`, `Spacer:2`, `Cover:1` | the same |
| Mirror image of `Coupler:1`, whose blind hole makes it a shape of the other hand | `Mirror1` | `Coupler:2` |
| Mirror image of `Spacer:1`, the same shape | `Mirror2` | `Spacer:3`, because `Spacer:2` is taken |
| Copies of `Bulkhead:1` in a pattern | `Rectangular Pattern1`, three times | `Bulkhead:2`, `Bulkhead:3`, `Bulkhead:4` |

`Cover:1` has the same shape as the spacers, so the shape alone doesn't say which part a copy is.
