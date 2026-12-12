/* Code more than one algorithm in src/hashes/ calls: the median threshold that pHash
 * applies to its DCT block and wHash to its LL band. */

#include "hashes/hashes.h"

#include <stdbool.h>
#include <stdint.h>

static void sorted_copy(float *sorted, const float *values, int m) {
    for (int i = 0; i < m; i++) {
        sorted[i] = values[i];
    }

    // Sort to find median (insertion sort)
    for (int i = 1; i < m; i++) {
        float key = sorted[i];
        int j = i - 1;
        while (j >= 0 && sorted[j] > key) {
            sorted[j + 1] = sorted[j];
            j--;
        }
        sorted[j + 1] = key;
    }
}

uint64_t ph_median_bitpack(const float *values, int n) {
    if (n <= 0 || n > 64) {
        return 0;
    }
    float sorted[64];
    sorted_copy(sorted, values, n);
    const float upper = sorted[n / 2];
    /* Taking the upper half includes any ties at its lower edge. Exclude the
     * whole group if that gives at least as good a balance (including a flat band). */
    int first = n / 2;
    int end = first + 1;
    while (first > 0 && sorted[first - 1] == upper) {
        first--;
    }
    while (end < n && sorted[end] == upper) {
        end++;
    }
    const bool include = first + end > n;
    uint64_t hash = 0;
    for (int i = 0; i < n; i++) {
        if (values[i] > upper || (include && values[i] == upper)) {
            hash |= 1ULL << i;
        }
    }
    return hash;
}

uint64_t ph_median_bitpack_margin(const float *values, int n, int median_from, float margin) {
    if (n <= 0 || n > 64 || median_from < 0 || median_from >= n) {
        return 0;
    }

    /* Every value gets a bit; only values[median_from..n-1] get a say in the median. */
    int m = n - median_from;
    float sorted[64];
    sorted_copy(sorted, values + median_from, m);

    float median;
    if (m % 2 == 0) {
        median = (sorted[m / 2 - 1] + sorted[m / 2]) * 0.5f;
    } else {
        median = sorted[m / 2];
    }

    /* margin is a fraction of the range of the values that set the median; 0 is a plain
     * median threshold. */
    const float threshold = median + margin * (sorted[m - 1] - sorted[0]);
    uint64_t hash = 0;
    for (int i = 0; i < n; i++) {
        if (values[i] > threshold) {
            hash |= (1ULL << i);
        }
    }

    return hash;
}
