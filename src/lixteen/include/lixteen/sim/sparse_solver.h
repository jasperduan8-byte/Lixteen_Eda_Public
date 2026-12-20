#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace lixteen::sim
{

struct SparseSolveResult
{
    bool                converged         = false;
    int                 iterations        = 0;
    double              relative_residual = 1.0;
    double              elapsed_ms        = 0.0;
    std::vector<double> x;
    std::string         error;
};

/**
 * Symmetric Positive Definite (SPD) Sparse Linear System Builder & Solver
 * using Compressed Sparse Row (CSR) storage and Symmetric Gauss-Seidel (SSOR)
 * Preconditioned Conjugate Gradient (PCG) for exact PDE solves (PI DCIR & 3D Thermal FVM).
 */
class SpdSparseSystem
{
public:
    explicit SpdSparseSystem(int num_unknowns = 0);

    void Reset(int num_unknowns);
    int  Size() const noexcept { return m_n; }

    /// Add symmetric branch conductance g between nodes i and j:
    /// A(i,i)+=g, A(j,j)+=g, A(i,j)-=g, A(j,i)-=g.
    void AddConductance(int i, int j, double g);

    /// Add shunt conductance g to ground (ambient) at node i: A(i,i) += g.
    void AddDiagonal(int i, double g);

    /// Add right-hand-side source term (current I or heat Q) at node i: b[i] += val.
    void AddRhs(int i, double val);

    /// Pin node i to exact Dirichlet value (voltage V0 or fixed temperature T0).
    void PinDirichlet(int i, double value);

    /// Build finalized CSR representation and solve A * x = b using SSOR-PCG.
    SparseSolveResult SolvePcg(double tol = 1e-10, int max_iters = 6000, double omega = 1.25) const;

    /// Multiply CSR matrix by vector y = A * x (for residual verification / transient stepping).
    void MultiplyRaw(const std::vector<double>& x, std::vector<double>& y) const;

private:
    int                                      m_n = 0;
    std::vector<std::map<int, double>>       m_rows;
    std::vector<double>                      m_rhs;
    std::vector<bool>                        m_pinned;
    std::vector<double>                      m_pinVal;
};

}  // namespace lixteen::sim
