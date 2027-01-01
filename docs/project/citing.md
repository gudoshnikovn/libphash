---
title: 'How to cite libphash'
description: 'How to cite libphash in a paper or a report: the citation file, what to state so that the hashes can be reproduced, and the sources of the algorithms.'
---

# Citing libphash

The repository has a [`CITATION.cff`](https://github.com/gudoshnikovn/libphash/blob/main/CITATION.cff)
file. *Cite this repository* on the [GitHub page](https://github.com/gudoshnikovn/libphash)
turns it into a BibTeX or an APA reference:

```yaml
--8<-- "CITATION.cff"
```

**State the version you used.** Hash values can change between minor releases, so the
version, the algorithm and every setting that is not the default are what lets someone
compute the same hashes. For JPEG files name the decoder as well
([Same hash on every machine](../theory/comparing.md#same-hash-on-every-machine)).

**Cite the algorithm's source too.** libphash implements published methods; the
[references](../references.md) have the full citation of each, and
[Algorithm provenance](../algorithm-provenance.md) says where the implementation differs.
