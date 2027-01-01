---
title: 'References: the papers behind each image hash'
description: 'The papers, libraries and documents that aHash, dHash, pHash, wHash, mHash, BMH, Radial and the color hashes in libphash are built on, with links.'
---

# References

The bibliography: every source the algorithms and their documentation rest on, where to
find it, and whether it was read. What each source says, what the library does and where
the two differ is in [Algorithm provenance](algorithm-provenance.md), which also has the
[summary by algorithm](algorithm-provenance.md#attribution-at-a-glance).

- **Rank** is how far a source can decide what an algorithm is, 1 the strongest: see
  [Source trust ranking](algorithm-provenance.md#source-trust-ranking).
- **Read** says whether the text itself was read in full. Where it was not, the entry names
  the source used in its place.

The papers are not in the repository: most are copyrighted by their publishers. Local
copies go into `papers/`, which git ignores.

## Papers, theses and posts

### [Z10]

Christoph Zauner, **"Implementation and Benchmarking of Perceptual Image Hash Functions"**,
Diplomarbeit, Upper Austria University of Applied Sciences, Hagenberg, July 2010.

- <https://www.phash.org/docs/pubs/thesis_zauner.pdf>, also at the
  [Internet Archive](https://archive.org/details/thesis_zauner_Implementation_and_benchmarking_of_perceptual_image_hash_functions)
- Rank 4 for the algorithms it describes, which are other people's · **Read**
- Used for pHash (§3.1.1, §3.2.1), mHash (§3.1.2, §3.2.2), Radial (§3.1.3, §3.2.3) and BMH
  (§3.1.4, §3.2.4)

### [K11]

Neal Krawetz, **"Looks Like It"**, The Hacker Factor Blog, 26 May 2011.

- <https://www.hackerfactor.com/blog/index.php?/archives/432-Looks-Like-It.html>
- Rank 3 for aHash, 4 for pHash · **Read**, in the Internet Archive's copy (the site
  refuses automated clients)
- Used for aHash, and for pHash as a second description. It quotes David Starkweather of
  pHash: "the dct hash is based on the low 2D DCT coefficients starting at the second from
  lowest, leaving out the first DC term. This excludes completely flat image information
  (i.e. solid colors) from being included in the hash description."

### [K13]

Neal Krawetz, **"Kind of Like That"**, The Hacker Factor Blog, 21 January 2013.

- <https://www.hackerfactor.com/blog/index.php?/archives/529-Kind-of-Like-That.html>
- Rank 3 · **Read**, in the Internet Archive's copy
- Used for dHash, which David Oftedal proposed in a comment on [K11](#k11)

### [CS04]

Baris Coskun, Bulent Sankur, **"Robust Video Hash Extraction"**, *Proc. European Signal
Processing Conference (EUSIPCO)*, 2004, pp. 2295–2298.

- <https://new.eurasip.org/Proceedings/Eusipco/Eusipco2004/defevent/papers/cr1542.pdf>,
  [doi:10.5281/zenodo.38458](https://doi.org/10.5281/zenodo.38458)
- Rank 1 for its video hash · **Read**
- [Z10](#z10) cites the authors' paper of that title, in Turkish and English, in *Proc. IEEE 12th Signal
  Processing and Communications Applications Conference (SIU)*, April 2004, pp. 292–295,
  [doi:10.1109/SIU.2004.1338317](https://doi.org/10.1109/SIU.2004.1338317). That one was
  **not read**.
- Used for pHash: the origin of its choice of coefficients

### [YGN06]

Bian Yang, Fan Gu, Xiamu Niu, **"Block Mean Value Based Image Perceptual Hashing"**, *Proc.
International Conference on Intelligent Information Hiding and Multimedia Signal Processing
(IIH-MSP)*, IEEE, 2006, pp. 167–172.

- <https://doi.org/10.1109/IIH-MSP.2006.265125>
- Rank 1 · **Not read** (paywall): the steps come from [Z10](#z10) §3.1.4
- Used for BMH

### [DR05]

C. De Roover, C. De Vleeschouwer, F. Lefèbvre, B. Macq, **"Robust image hashing based on
radial variance of pixels"**, *Proc. IEEE International Conference on Image Processing
(ICIP)*, vol. 3, September 2005, pp. 77–80.

- <https://doi.org/10.1109/ICIP.2005.1530332>
- Rank 1 · **Not read** (paywall): the steps come from [DR05b](#dr05b), by the same
  authors, and from [Z10](#z10) §3.1.3 and §3.2.3
- Used for Radial

### [DR05b]

C. De Roover, C. De Vleeschouwer, F. Lefèbvre, B. Macq, **"Key-frame radial projection for
robust video hashing"**, *Proc. Workshop on Image Analysis for Multimedia Interactive
Services (WIAMIS)*, Montreux, April 2005.

- <https://research.dial.uclouvain.be/handle/2078.5/247715>
- Rank 1 · **Read**
- Used for Radial: its section 2 describes the image hash

### [LML02]

F. Lefèbvre, B. Macq, J.-D. Legat, **"RASH: RAdon Soft Hash algorithm"**, *Proc. European
Signal Processing Conference (EUSIPCO)*, vol. I, September 2002, pp. 299–302.

- <https://new.eurasip.org/Proceedings/Eusipco/2002/articles/paper745.pdf>
- Rank 1 for the predecessor of Radial · **Read**
- Background: a different hash, which keeps one point of each projection

### [St05]

F.-X. Standaert, F. Lefèbvre, G. Rouvroy, B. Macq, J.-J. Quisquater, J.-D. Legat,
**"Practical evaluation of a radial soft hash algorithm"**, *Proc. International Conference
on Information Technology: Coding and Computing (ITCC)*, vol. 2, IEEE, April 2005,
pp. 89–94.

- <https://doi.org/10.1109/ITCC.2005.229>, open copy at
  <https://perso.uclouvain.be/fstandae/PUBLIS/26.pdf>
- Rank 1 for the radial variance vector · **Read**
- Used for Radial: the definition of the line and of the variance along it

### [MH80]

D. Marr, E. Hildreth, **"Theory of edge detection"**, *Proceedings of the Royal Society of
London B*, 207(1167):187–217, February 1980.

- <https://doi.org/10.1098/rspb.1980.0020>
- Rank 1 for the operator · **Not read**: the operator is as [Z10](#z10) §3.1.2 and pHash's
  code give it
- Used for mHash

### [SB91]

M. J. Swain, D. H. Ballard, **"Color Indexing"**, *International Journal of Computer Vision*
7(1):11–32, 1991.

- <https://doi.org/10.1007/BF00130487>
- Rank 1 · **Not read** (paywall, and no open copy was found): the method comes from
  secondary descriptions, rank 4
- Used for ColorHash

### [SO95]

Markus Stricker, Markus Orengo, **"Similarity of color images"**, *Proc. SPIE 2420, Storage
and Retrieval for Image and Video Databases III*, 1995, pp. 381–392.

- <https://doi.org/10.1117/12.205308>
- Rank 1 · **Not read** (paywall): the formulas come from [Ke05](#ke05)
- Used for ColorMoments

### [Ke05]

Noah Keen, **"Color Moments"**, University of Edinburgh, CVonline course notes, 10 February
2005.

- <https://homepages.inf.ed.ac.uk/rbf/CVonline/LOCAL_COPIES/AV0405/KEEN/av_as2_nkeen.pdf>
- Rank 4, student coursework · **Read**
- Used for ColorMoments, in place of [SO95](#so95)

### [Pe16]

Dmitry Petrov, **"Wavelet image hash in Python"**, FullStackML, 2 July 2016.

- <https://fullstackml.com/wavelet-image-hash-in-python-3504fdd282b5>
- Rank 3 · **Read**, in the Internet Archive's copy
- Used for wHash, by the author of ImageHash's `whash`

### [VKJM00]

R. Venkatesan, S.-M. Koon, M. H. Jakubowski, P. Moulin, **"Robust Image Hashing"**, *Proc.
IEEE International Conference on Image Processing (ICIP)*, vol. 3, 2000, pp. 664–666.

- <https://doi.org/10.1109/ICIP.2000.899541>
- **Read**
- Related work: a keyed wavelet hash, [not the source of wHash](algorithm-provenance.md#4-whash--wavelet-hash)

### [ME06]

V. Monga, B. L. Evans, **"Perceptual Image Hashing Via Feature Points: Performance
Evaluation and Tradeoffs"**, *IEEE Transactions on Image Processing* 15(11):3452–3465, 2006.

- <https://doi.org/10.1109/TIP.2006.881948>
- **Read**, in the authors' draft
- Related work, cited by the [methodology](methodology.md#the-premise-what-problem-this-library-solves)

### [DC20]

B. Dolhansky, C. Canton Ferrer, **"Adversarial collision attacks on image hashing
functions"**, arXiv:2011.09473, 2020.

- <https://arxiv.org/abs/2011.09473>
- **Abstract read**
- Cited for the threat model in
  [Perceptual hashing](theory/perceptual-hashing.md#what-a-perceptual-hash-is-not): exact
  collisions "can be replicated across nearly every image pair and hash type (including
  both deep and non-learned hashes)", and an adversary "can poison the image lookup table
  of a duplicate image detection service"

## Implementations

Read at the commits below; how they are read, and what is not taken from them, is in
[Reading other people's implementations](algorithm-provenance.md#reading-other-peoples-implementations).

### [pHash]

Evan Klinger, David Starkweather, **pHash**. GPL-3.0, or a commercial license.

- <https://github.com/aetilius/pHash>, read at
  [`e5bdad1`](https://github.com/aetilius/pHash/tree/e5bdad184f88c6d0e43f188c634b5e2e10ab7779)
  (June 2026), with its history; the
  [design page](https://phash.org/docs/design.html)
- Rank 3 for the DCT hash and the Marr–Hildreth hash, which have no paper; 4 for the radial
  hash

### [IH]

Johannes Buchner and contributors, **ImageHash**. BSD 2-clause.

- <https://github.com/JohannesBuchner/imagehash>, read at
  [`60556df`](https://github.com/JohannesBuchner/imagehash/tree/60556dfd72fb9cfc9bb4c48a22ec31e1f5bb6221)
  (December 2026)
- Rank 3 for `whash`, contributed by [its author](#pe16); 4 for the rest

### [CV]

**OpenCV** `img_hash`, in `opencv_contrib`. Apache-2.0.

- <https://github.com/opencv/opencv_contrib/tree/b0b0465381d21c685d26b32c85cece92b59ad8a6/modules/img_hash>
  (December 2026)
- Rank 4

## Adding to this file

An algorithm added, or changed on the strength of a source, comes with:

1. the source here: full citation, a link that resolves, its rank, and whether it was read
   or a restatement was used;
2. its section in [Algorithm provenance](algorithm-provenance.md), with every difference and
   the reason for it;
3. the citation in the header comment of its file in `src/hashes/`.
