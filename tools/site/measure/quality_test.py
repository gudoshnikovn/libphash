"""Focused checks for the fixed-FAR cutoff and the ABO pairing contract.

Run with the site environment:
    PYTHONPATH=tools/site build/site-venv/bin/python -m measure.quality_test
"""
from collections import Counter
from itertools import combinations
import unittest

import numpy as np

import fetch_corpus
import fetch_products
from measure.quality import accepted, fixed_far, pair_kind


class FixedFarTest(unittest.TestCase):
    def test_budget_uses_integer_floor_and_keeps_a_whole_tie(self):
        negatives = np.r_[0, 2, np.full(1997, 3)]
        threshold = fixed_far(negatives, lower=True, ideal=0, bits=True)
        self.assertEqual(threshold, 1)
        self.assertEqual(accepted(negatives, threshold, lower=True), 1)
        self.assertEqual(accepted(np.array([1, 2]), threshold, lower=True), 1)

    def test_budget_cannot_split_a_tie_at_the_best_score(self):
        negatives = np.r_[0, 0, np.full(998, 1)]
        threshold = fixed_far(negatives, lower=True, ideal=0, bits=True)
        self.assertIsNone(threshold)
        self.assertEqual(accepted(negatives, threshold, lower=True), 0)

    def test_float_threshold_excludes_the_first_disallowed_score(self):
        negatives = np.r_[0.96, 0.95, 0.95, np.full(997, 0.3)]
        threshold = fixed_far(negatives, lower=False, ideal=1, bits=False)
        self.assertEqual(threshold, np.nextafter(0.95, np.inf))
        self.assertEqual(accepted(negatives, threshold, lower=False), 1)
        self.assertEqual(accepted(np.array([threshold, 0.95]), threshold, lower=False), 1)

    def test_float_threshold_for_a_distance(self):
        negatives = np.r_[1.0, 2.0, 2.0, np.full(997, 3.0)]
        threshold = fixed_far(negatives, lower=True, ideal=0, bits=False)
        self.assertEqual(threshold, np.nextafter(2.0, -np.inf))
        self.assertEqual(accepted(negatives, threshold, lower=True), 1)


class PhotoPairsTest(unittest.TestCase):
    def test_manifest_pair_counts(self):
        commons = len(fetch_corpus.read_manifest())
        products = fetch_products.read_manifest()
        counts = Counter(pair_kind(i, j, commons, products)
                         for i, j in combinations(range(commons + len(products)), 2))
        self.assertEqual(counts, {"commons": 19900, "cross": 95000, "abo": 112135,
                                  "same_listing": 350, "same_model": 90})


if __name__ == "__main__":
    unittest.main()
