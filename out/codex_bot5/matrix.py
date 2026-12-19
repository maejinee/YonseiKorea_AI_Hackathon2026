"""Finite-iteration regret matching for a restricted zero-sum matrix."""
def solve_matrix(matrix, iterations=160):
    rows, cols = len(matrix), len(matrix[0])
    positive_r, positive_c = [0.0]*rows, [0.0]*cols
    average_r, average_c = [0.0]*rows, [0.0]*cols
    low, high = min(map(min,matrix)), max(map(max,matrix))
    scale = max(1.0, high-low)
    a = [[(v-low)/scale for v in row] for row in matrix]
    warmup=iterations//4
    for iteration in range(iterations):
        sr, sc = sum(positive_r), sum(positive_c)
        p = [v/sr for v in positive_r] if sr else [1/rows]*rows
        q = [v/sc for v in positive_c] if sc else [1/cols]*cols
        u = [sum(v*q[j] for j,v in enumerate(row)) for row in a]
        v = [sum(p[i]*a[i][j] for i in range(rows)) for j in range(cols)]
        expected = sum(p[i]*u[i] for i in range(rows))
        for i in range(rows):
            positive_r[i] = max(0.0,positive_r[i]+u[i]-expected)
            if iteration>=warmup:average_r[i] += p[i]
        for j in range(cols):
            positive_c[j] = max(0.0,positive_c[j]+expected-v[j])
            if iteration>=warmup:average_c[j] += q[j]
    p, q = [v/(iterations-warmup) for v in average_r], [v/(iterations-warmup) for v in average_c]
    lower = min(sum(p[i]*matrix[i][j] for i in range(rows)) for j in range(cols))
    upper = max(sum(q[j]*matrix[i][j] for j in range(cols)) for i in range(rows))
    return (lower+upper)/2, p, q, max(0.0,upper-lower)
