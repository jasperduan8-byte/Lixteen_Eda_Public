#include "lixteen/library/ipc7351_wizard.h"
#include "lixteen/library/stock_envelopes.h"
#include <lixteen/contracts/library_contract.h>
#include "lixteen/util/fs.h"
#include "lixteen/util/sexpr.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <set>
#include <sstream>

namespace lixteen::library
{

namespace
{

double RoundStep(double value, double step)
{
    if (step <= 0.0) return value;
    return std::round(value / step) * step;
}

double CeilStep(double value, double step)
{
    if (step <= 0.0) return value;
    return std::ceil(value / step - 1e-9) * step;
}

std::string FmtNum(double v, int prec = 4)
{
    if (std::abs(v) < 1e-7) v = 0.0;
    std::ostringstream os;
    os << std::fixed << std::setprecision(prec) << v;
    std::string s = os.str();
    if (s.find('.') != std::string::npos)
    {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    if (s == "-0" || s.empty()) s = "0";
    return s;
}

std::string FmtCompactDim(double v)
{
    return FmtNum(RoundStep(v, 0.01), 2);
}

inline std::string EscapeSexpr(std::string_view s)
{
    return lixteen::util::EscapeSexprString(s);
}

std::string SanitizeFileStem(std::string_view raw)
{
    return lixteen::util::SanitizeSafeFileStem(raw, "Lixteen_Custom_FP");
}

const char* DensityCode(IpcDensityLevel d)
{
    switch (d)
    {
    case IpcDensityLevel::Least: return "L";
    case IpcDensityLevel::Most: return "M";
    case IpcDensityLevel::Nominal:
    default: return "N";
    }
}

double DensityCourtyardExcess(IpcDensityLevel d, IpcPackageArchetype arch)
{
    if (arch == IpcPackageArchetype::BGA)
    {
        switch (d)
        {
        case IpcDensityLevel::Least: return 0.50;
        case IpcDensityLevel::Most: return 2.00;
        case IpcDensityLevel::Nominal:
        default: return 1.00;
        }
    }
    switch (d)
    {
    case IpcDensityLevel::Least: return 0.10;
    case IpcDensityLevel::Most: return 0.50;
    case IpcDensityLevel::Nominal:
    default: return 0.25;
    }
}

struct FilletGoals
{
    double jt = 0.35;
    double jh = 0.35;
    double js = 0.03;
};

FilletGoals LookupIpcFilletGoals(IpcPackageArchetype arch,
                                 IpcDensityLevel     density,
                                 double              pitch_mm,
                                 double              body_w_mm)
{
    // Exact IPC-7351B/C Table 3-2 / 3-3 / 3-5 / 3-13 solder joint fillet goals (mm).
    if (arch == IpcPackageArchetype::SOP_SOIC ||
        arch == IpcPackageArchetype::TSSOP ||
        arch == IpcPackageArchetype::QFP_LQFP ||
        arch == IpcPackageArchetype::SOT_SOD ||
        arch == IpcPackageArchetype::ConnectorSmd)
    {
        const bool fine = (pitch_mm > 0.0 && pitch_mm <= 0.625);
        if (fine)
        {
            switch (density)
            {
            case IpcDensityLevel::Least: return {0.15, 0.25, -0.04};
            case IpcDensityLevel::Most: return {0.55, 0.45, 0.01};
            case IpcDensityLevel::Nominal:
            default: return {0.35, 0.35, -0.02};
            }
        }
        switch (density)
        {
        case IpcDensityLevel::Least: return {0.15, 0.25, 0.01};
        case IpcDensityLevel::Most: return {0.55, 0.45, 0.05};
        case IpcDensityLevel::Nominal:
        default: return {0.35, 0.35, 0.03};
        }
    }

    if (arch == IpcPackageArchetype::QFN_DFN)
    {
        // IPC-7351B/C Table 3-13 QFN/SON/DFN No-Lead perimeter fillets
        switch (density)
        {
        case IpcDensityLevel::Least: return {0.20, 0.00, -0.04};
        case IpcDensityLevel::Most: return {0.40, 0.00, -0.04};
        case IpcDensityLevel::Nominal:
        default: return {0.30, 0.00, -0.04};
        }
    }

    if (arch == IpcPackageArchetype::Chip2Pin)
    {
        // IPC-7351B/C Table 3-5 (Chip >= 1608 metric vs < 1608 metric)
        const bool smallChip = (body_w_mm < 1.50);
        if (smallChip)
        {
            switch (density)
            {
            case IpcDensityLevel::Least: return {0.10, 0.00, -0.05};
            case IpcDensityLevel::Most: return {0.30, 0.00, 0.05};
            case IpcDensityLevel::Nominal:
            default: return {0.20, 0.00, 0.00};
            }
        }
        switch (density)
        {
        case IpcDensityLevel::Least: return {0.15, -0.05, -0.05};
        case IpcDensityLevel::Most: return {0.55, -0.05, 0.05};
        case IpcDensityLevel::Nominal:
        default: return {0.35, -0.05, 0.00};
        }
    }

    return {0.25, 0.10, 0.00};
}

/// Core IPC-7351B/C RSS land pattern equations for opposing lead pairs.
void ComputeIpcRssPad(double  l_nom,
                      double  l_tol,
                      double  t_nom,
                      double  t_tol,
                      double  w_nom,
                      double  w_tol,
                      double  f_tol,
                      double  p_tol,
                      const FilletGoals& fg,
                      double& out_z_max,
                      double& out_g_min,
                      double& out_x_max,
                      double& out_pad_len,
                      double& out_pad_wid,
                      double& out_center_span)
{
    const double l_min = std::max(0.20, l_nom - std::abs(l_tol));
    const double l_max = std::max(l_min, l_nom + std::abs(l_tol));
    const double t_min = std::max(0.05, t_nom - std::abs(t_tol));
    const double t_max = std::max(t_min, t_nom + std::abs(t_tol));
    const double w_min = std::max(0.05, w_nom - std::abs(w_tol));
    const double w_max = std::max(w_min, w_nom + std::abs(w_tol));

    const double c_l = l_max - l_min;
    const double c_t = t_max - t_min;
    const double c_w = w_max - w_min;

    const double s_max = std::max(0.0, l_max - 2.0 * t_min);
    const double c_s   = std::sqrt(c_l * c_l + 4.0 * c_t * c_t);

    const double rss_z = std::sqrt(c_l * c_l + f_tol * f_tol + p_tol * p_tol);
    const double rss_g = std::sqrt(c_s * c_s + f_tol * f_tol + p_tol * p_tol);
    const double rss_x = std::sqrt(c_w * c_w + f_tol * f_tol + p_tol * p_tol);

    out_z_max = l_min + 2.0 * fg.jt + rss_z;
    out_g_min = std::max(0.10, s_max - 2.0 * fg.jh - rss_g);
    out_x_max = std::max(0.12, w_min + 2.0 * fg.js + rss_x);

    if (out_z_max <= out_g_min + 0.20)
    {
        out_z_max = out_g_min + std::max(0.40, 2.0 * t_nom);
    }

    out_pad_len     = RoundStep((out_z_max - out_g_min) * 0.5, 0.01);
    out_pad_wid     = RoundStep(out_x_max, 0.01);
    out_center_span = RoundStep((out_z_max + out_g_min) * 0.5, 0.01);
}

// ============================================================================
// Pure C++20 Watertight ISO-10303-21 AP214 STEP B-Rep Builder
// ============================================================================
class StepAp214Builder
{
public:
    explicit StepAp214Builder(std::string_view product_name)
        : m_productName(SanitizeFileStem(product_name))
    {
    }

    void AddBox(double x0, double y0, double z0,
                double x1, double y1, double z1,
                double r, double g, double b,
                std::string_view label = "SOLID")
    {
        if (x1 < x0) std::swap(x0, x1);
        if (y1 < y0) std::swap(y0, y1);
        if (z1 < z0) std::swap(z0, z1);
        if ((x1 - x0) < 1e-4 || (y1 - y0) < 1e-4 || (z1 - z0) < 1e-4)
            return;

        // 8 vertices
        const double vx[8] = {x0, x1, x1, x0, x0, x1, x1, x0};
        const double vy[8] = {y0, y0, y1, y1, y0, y0, y1, y1};
        const double vz[8] = {z0, z0, z0, z0, z1, z1, z1, z1};
        int vp[8];
        for (int i = 0; i < 8; ++i)
        {
            const int pt = addCartesianPoint(vx[i], vy[i], vz[i]);
            vp[i]        = emit("VERTEX_POINT('',#" + std::to_string(pt) + ")");
        }

        // 12 unique edges (oriented a -> b)
        static constexpr int kEdges[12][2] = {
            {0, 1}, {1, 2}, {2, 3}, {3, 0},  // 0..3 bottom
            {4, 5}, {5, 6}, {6, 7}, {7, 4},  // 4..7 top
            {0, 4}, {1, 5}, {2, 6}, {3, 7}   // 8..11 verticals
        };
        int ec[12];
        for (int e = 0; e < 12; ++e)
        {
            const int    va = kEdges[e][0];
            const int    vb = kEdges[e][1];
            const double dx = vx[vb] - vx[va];
            const double dy = vy[vb] - vy[va];
            const double dz = vz[vb] - vz[va];
            const double ln = std::sqrt(dx * dx + dy * dy + dz * dz);
            const int    p0 = addCartesianPoint(vx[va], vy[va], vz[va]);
            const int    dr = addDirection(dx / ln, dy / ln, dz / ln);
            const int    vc = emit("VECTOR('',#" + std::to_string(dr) + "," + FmtNum(ln, 5) + ")");
            const int    li = emit("LINE('',#" + std::to_string(p0) + ",#" + std::to_string(vc) + ")");
            ec[e]           = emit("EDGE_CURVE('',#" + std::to_string(vp[va]) + ",#" +
                                   std::to_string(vp[vb]) + ",#" + std::to_string(li) + ",.T.)");
        }

        struct FaceDef
        {
            double ox, oy, oz;
            double nx, ny, nz;
            double rx, ry, rz;
            int    eidx[4];
            bool   same[4];
        };

        // 6 manifold outward-normal planar faces (every shared edge traversed once forward, once reverse)
        const FaceDef faces[6] = {
            // Bottom (z=z0, n=(0,0,-1)): v0->v3->v2->v1
            {x0, y0, z0, 0, 0, -1, 1, 0, 0, {3, 2, 1, 0}, {false, false, false, false}},
            // Top (z=z1, n=(0,0,+1)): v4->v5->v6->v7
            {x0, y0, z1, 0, 0, 1, 1, 0, 0, {4, 5, 6, 7}, {true, true, true, true}},
            // Front (y=y0, n=(0,-1,0)): v0->v1->v5->v4
            {x0, y0, z0, 0, -1, 0, 1, 0, 0, {0, 9, 4, 8}, {true, true, false, false}},
            // Back (y=y1, n=(0,+1,0)): v2->v3->v7->v6
            {x1, y1, z0, 0, 1, 0, -1, 0, 0, {2, 11, 6, 10}, {true, true, false, false}},
            // Left (x=x0, n=(-1,0,0)): v3->v0->v4->v7
            {x0, y1, z0, -1, 0, 0, 0, -1, 0, {3, 8, 7, 11}, {true, true, false, false}},
            // Right (x=x1, n=(+1,0,0)): v1->v2->v6->v5
            {x1, y0, z0, 1, 0, 0, 0, 1, 0, {1, 10, 5, 9}, {true, true, false, false}},
        };

        std::vector<int> faceIds;
        faceIds.reserve(6);
        for (const auto& f : faces)
        {
            std::ostringstream oeList;
            for (int k = 0; k < 4; ++k)
            {
                const int oe = emit("ORIENTED_EDGE('',*,*,#" + std::to_string(ec[f.eidx[k]]) + "," +
                                    (f.same[k] ? ".T." : ".F.") + ")");
                if (k > 0) oeList << ",";
                oeList << "#" << oe;
            }
            const int loop = emit("EDGE_LOOP('',(" + oeList.str() + "))");
            const int fb   = emit("FACE_OUTER_BOUND('',#" + std::to_string(loop) + ",.T.)");
            const int op   = addCartesianPoint(f.ox, f.oy, f.oz);
            const int nd   = addDirection(f.nx, f.ny, f.nz);
            const int rd   = addDirection(f.rx, f.ry, f.rz);
            const int ax   = emit("AXIS2_PLACEMENT_3D('',#" + std::to_string(op) + ",#" +
                                  std::to_string(nd) + ",#" + std::to_string(rd) + ")");
            const int pl   = emit("PLANE('',#" + std::to_string(ax) + ")");
            const int af   = emit("ADVANCED_FACE('',(#" + std::to_string(fb) + "),#" + std::to_string(pl) + ",.T.)");
            faceIds.push_back(af);
        }

        std::ostringstream flist;
        for (size_t i = 0; i < faceIds.size(); ++i)
        {
            if (i > 0) flist << ",";
            flist << "#" << faceIds[i];
        }
        const int shell = emit("CLOSED_SHELL('',(" + flist.str() + "))");
        const int solid = emit("MANIFOLD_SOLID_BREP('" + std::string(label) + "',#" + std::to_string(shell) + ")");
        m_solids.push_back(solid);

        const int style = getOrCreateColorStyle(r, g, b);
        const int si    = emit("STYLED_ITEM('',(#" + std::to_string(style) + "),#" + std::to_string(solid) + ")");
        m_styledItems.push_back(si);
    }

    std::string Finish()
    {
        const int appCtx = emit("APPLICATION_CONTEXT('automotive design')");
        (void)emit("APPLICATION_PROTOCOL_DEFINITION('international standard','automotive_design',2000,#" +
                   std::to_string(appCtx) + ")");
        const int prodCtx = emit("PRODUCT_CONTEXT('',#" + std::to_string(appCtx) + ",'mechanical')");
        const int prod    = emit("PRODUCT('" + m_productName + "','" + m_productName + "','',(#" +
                                 std::to_string(prodCtx) + "))");
        const int pdfCtx  = emit("PRODUCT_DEFINITION_CONTEXT('part definition',#" + std::to_string(appCtx) + ",'design')");
        const int pdfForm = emit("PRODUCT_DEFINITION_FORMATION('','',#" + std::to_string(prod) + ")");
        const int prodDef = emit("PRODUCT_DEFINITION('design','',#" + std::to_string(pdfForm) + ",#" +
                                 std::to_string(pdfCtx) + ")");
        const int pds     = emit("PRODUCT_DEFINITION_SHAPE('',$,#" + std::to_string(prodDef) + ")");

        const int lenUnit = emit("(LENGTH_UNIT()NAMED_UNIT(*)SI_UNIT(.MILLI.,.METRE.))");
        const int angUnit = emit("(NAMED_UNIT(*)PLANE_ANGLE_UNIT()SI_UNIT($,.RADIAN.))");
        const int saUnit  = emit("(NAMED_UNIT(*)SI_UNIT($,.STERADIAN.)SOLID_ANGLE_UNIT())");
        const int unc     = emit("UNCERTAINTY_MEASURE_WITH_UNIT(LENGTH_MEASURE(1.E-06),#" +
                                 std::to_string(lenUnit) + ",'distance_accuracy_value','confusion accuracy')");
        const int geomCtx = emit("(GEOMETRIC_REPRESENTATION_CONTEXT(3)GLOBAL_UNCERTAINTY_ASSIGNED_CONTEXT((#" +
                                 std::to_string(unc) + "))GLOBAL_UNIT_ASSIGNED_CONTEXT((#" +
                                 std::to_string(lenUnit) + ",#" + std::to_string(angUnit) + ",#" +
                                 std::to_string(saUnit) + "))REPRESENTATION_CONTEXT('Context #1','3D Context with UNIT and UNCERTAINTY'))");

        const int origPt  = addCartesianPoint(0.0, 0.0, 0.0);
        const int zDir    = addDirection(0.0, 0.0, 1.0);
        const int xDir    = addDirection(1.0, 0.0, 0.0);
        const int worldAx = emit("AXIS2_PLACEMENT_3D('',#" + std::to_string(origPt) + ",#" +
                                 std::to_string(zDir) + ",#" + std::to_string(xDir) + ")");

        std::ostringstream repItems;
        repItems << "#" << worldAx;
        for (int sid : m_solids) repItems << ",#" << sid;
        const int brepRep = emit("ADVANCED_BREP_SHAPE_REPRESENTATION('" + m_productName + "',(" +
                                 repItems.str() + "),#" + std::to_string(geomCtx) + ")");
        (void)emit("SHAPE_DEFINITION_REPRESENTATION(#" + std::to_string(pds) + ",#" + std::to_string(brepRep) + ")");

        if (!m_styledItems.empty())
        {
            std::ostringstream siList;
            for (size_t i = 0; i < m_styledItems.size(); ++i)
            {
                if (i > 0) siList << ",";
                siList << "#" << m_styledItems[i];
            }
            (void)emit("MECHANICAL_DESIGN_GEOMETRIC_PRESENTATION_REPRESENTATION('',(" +
                       siList.str() + "),#" + std::to_string(geomCtx) + ")");
        }

        std::ostringstream out;
        out << "ISO-10303-21;\n"
            << "HEADER;\n"
            << "FILE_DESCRIPTION(('Lixteen EDA IPC-7351 Parametric 3D Model'),'2;1');\n"
            << "FILE_NAME('" << m_productName << ".step','2026-12-15T00:00:00',('Lixteen EDA'),('Lixteen EDA'),'Lixteen IPC-7351 Generator','Lixteen EDA','');\n"
            << "FILE_SCHEMA(('AUTOMOTIVE_DESIGN { 1 0 10303 214 1 1 1 1 }'));\n"
            << "ENDSEC;\n"
            << "DATA;\n"
            << m_entities.str()
            << "ENDSEC;\n"
            << "END-ISO-10303-21;\n";
        return out.str();
    }

private:
    int emit(const std::string& expr)
    {
        const int id = ++m_nextId;
        m_entities << "#" << id << "=" << expr << ";\n";
        return id;
    }

    int addCartesianPoint(double x, double y, double z)
    {
        return emit("CARTESIAN_POINT('',(" + FmtNum(x, 5) + "," + FmtNum(y, 5) + "," + FmtNum(z, 5) + "))");
    }

    int addDirection(double x, double y, double z)
    {
        return emit("DIRECTION('',(" + FmtNum(x, 6) + "," + FmtNum(y, 6) + "," + FmtNum(z, 6) + "))");
    }

    int getOrCreateColorStyle(double r, double g, double b)
    {
        const std::string key = FmtNum(r, 3) + "_" + FmtNum(g, 3) + "_" + FmtNum(b, 3);
        for (const auto& kv : m_colorStyles)
        {
            if (kv.first == key) return kv.second;
        }
        const int rgb  = emit("COLOUR_RGB(''," + FmtNum(r, 4) + "," + FmtNum(g, 4) + "," + FmtNum(b, 4) + ")");
        const int fasc = emit("FILL_AREA_STYLE_COLOUR('',#" + std::to_string(rgb) + ")");
        const int fas  = emit("FILL_AREA_STYLE('',(#" + std::to_string(fasc) + "))");
        const int ssfa = emit("SURFACE_STYLE_FILL_AREA(#" + std::to_string(fas) + ")");
        const int sss  = emit("SURFACE_SIDE_STYLE('',(#" + std::to_string(ssfa) + "))");
        const int ssu  = emit("SURFACE_STYLE_USAGE(.BOTH.,#" + std::to_string(sss) + ")");
        const int psa  = emit("PRESENTATION_STYLE_ASSIGNMENT((#" + std::to_string(ssu) + "))");
        m_colorStyles.emplace_back(key, psa);
        return psa;
    }

    std::string                             m_productName;
    int                                     m_nextId = 0;
    std::ostringstream                      m_entities;
    std::vector<int>                        m_solids;
    std::vector<int>                        m_styledItems;
    std::vector<std::pair<std::string, int>> m_colorStyles;
};

void EmitVrmlBox(std::ostringstream& os,
                 double cx_mm, double cy_pcb_mm, double cz_mm,
                 double sx_mm, double sy_mm, double sz_mm,
                 double r, double g, double b, double shininess = 0.35)
{
    constexpr double kToVrml = 1.0 / 2.54;  // KiCad VRML unit = 0.1 inch (2.54 mm)
    if (sx_mm < 1e-4 || sy_mm < 1e-4 || sz_mm < 1e-4) return;
    os << "Transform {\n"
       << "  translation " << FmtNum(cx_mm * kToVrml, 5) << " "
       << FmtNum((-cy_pcb_mm) * kToVrml, 5) << " " << FmtNum(cz_mm * kToVrml, 5) << "\n"
       << "  children [ Shape {\n"
       << "    appearance Appearance { material Material { diffuseColor "
       << FmtNum(r, 3) << " " << FmtNum(g, 3) << " " << FmtNum(b, 3)
       << " specularColor 0.35 0.35 0.35 shininess " << FmtNum(shininess, 2) << " } }\n"
       << "    geometry Box { size " << FmtNum(sx_mm * kToVrml, 5) << " "
       << FmtNum(sy_mm * kToVrml, 5) << " " << FmtNum(sz_mm * kToVrml, 5) << " }\n"
       << "  } ]\n"
       << "}\n";
}

}  // namespace

std::string FormatJedecBgaRowLabel(int row_index)
{
    // JEDEC JEP95 standard 20-letter alphabet (explicitly excludes I, O, Q, S, X, Z)
    static constexpr const char kAlphabet[] = "ABCDEFGHJKLMNPRTUVWY";
    static constexpr int        kBase       = 20;
    if (row_index < 0) return "A";
    if (row_index < kBase)
    {
        return std::string(1, kAlphabet[row_index]);
    }
    const int hi = (row_index / kBase) - 1;
    const int lo = row_index % kBase;
    std::string res;
    if (hi >= 0 && hi < kBase) res.push_back(kAlphabet[hi]);
    else res.push_back('Z');
    res.push_back(kAlphabet[lo]);
    return res;
}

IpcFootprintParams MakeDefaultIpcFootprintParams(IpcPackageArchetype archetype)
{
    IpcFootprintParams p;
    p.archetype = archetype;
    p.density   = IpcDensityLevel::Nominal;
    p.revision  = IpcStandardRevision::IPC_7351C;
    switch (archetype)
    {
    case IpcPackageArchetype::SOP_SOIC:
        p.pin_count        = 8;
        p.pitch_mm         = 1.27;
        p.body_w_mm        = 3.90;
        p.body_h_mm        = 4.90;
        p.body_z_mm        = 1.65;
        p.lead_span_nom_mm = 6.00;
        p.lead_span_tol_mm = 0.20;
        p.lead_len_nom_mm  = 0.80;
        p.lead_len_tol_mm  = 0.20;
        p.lead_wid_nom_mm  = 0.42;
        p.lead_wid_tol_mm  = 0.08;
        break;
    case IpcPackageArchetype::TSSOP:
        p.pin_count        = 16;
        p.pitch_mm         = 0.65;
        p.body_w_mm        = 4.40;
        p.body_h_mm        = 5.00;
        p.body_z_mm        = 1.10;
        p.lead_span_nom_mm = 6.40;
        p.lead_span_tol_mm = 0.20;
        p.lead_len_nom_mm  = 0.60;
        p.lead_len_tol_mm  = 0.15;
        p.lead_wid_nom_mm  = 0.24;
        p.lead_wid_tol_mm  = 0.05;
        break;
    case IpcPackageArchetype::QFN_DFN:
        p.pin_count        = 24;
        p.pitch_mm         = 0.50;
        p.body_w_mm        = 4.00;
        p.body_h_mm        = 4.00;
        p.body_z_mm        = 0.85;
        p.lead_span_nom_mm = 4.00;
        p.lead_span_tol_mm = 0.10;
        p.lead_len_nom_mm  = 0.45;
        p.lead_len_tol_mm  = 0.08;
        p.lead_wid_nom_mm  = 0.25;
        p.lead_wid_tol_mm  = 0.05;
        p.has_exposed_pad  = true;
        p.ep_w_mm          = 2.60;
        p.ep_h_mm          = 2.60;
        p.ep_paste_grid_x  = 2;
        p.ep_paste_grid_y  = 2;
        p.thermal_via_rows = 2;
        p.thermal_via_cols = 2;
        break;
    case IpcPackageArchetype::QFP_LQFP:
        p.pin_count        = 48;
        p.pitch_mm         = 0.50;
        p.body_w_mm        = 7.00;
        p.body_h_mm        = 7.00;
        p.body_z_mm        = 1.40;
        p.lead_span_nom_mm = 9.00;
        p.lead_span_tol_mm = 0.20;
        p.lead_len_nom_mm  = 0.60;
        p.lead_len_tol_mm  = 0.15;
        p.lead_wid_nom_mm  = 0.22;
        p.lead_wid_tol_mm  = 0.05;
        break;
    case IpcPackageArchetype::BGA:
        p.bga_rows         = 8;
        p.bga_cols         = 8;
        p.pin_count        = 64;
        p.pitch_mm         = 0.65;
        p.row_pitch_mm     = 0.65;
        p.body_w_mm        = 6.00;
        p.body_h_mm        = 6.00;
        p.body_z_mm        = 1.15;
        p.lead_wid_nom_mm  = 0.35;  // nominal solder ball diameter
        p.lead_wid_tol_mm  = 0.05;
        p.bga_solder_mask_defined = false;
        break;
    case IpcPackageArchetype::Chip2Pin:
        p.pin_count        = 2;
        p.pitch_mm         = 1.60;
        p.body_w_mm        = 1.60;
        p.body_h_mm        = 0.80;
        p.body_z_mm        = 0.55;
        p.lead_span_nom_mm = 1.60;
        p.lead_span_tol_mm = 0.10;
        p.lead_len_nom_mm  = 0.30;
        p.lead_len_tol_mm  = 0.10;
        p.lead_wid_nom_mm  = 0.80;
        p.lead_wid_tol_mm  = 0.10;
        break;
    case IpcPackageArchetype::SOT_SOD:
        p.pin_count        = 5;
        p.pitch_mm         = 0.95;
        p.body_w_mm        = 1.60;
        p.body_h_mm        = 2.90;
        p.body_z_mm        = 1.15;
        p.lead_span_nom_mm = 2.80;
        p.lead_span_tol_mm = 0.20;
        p.lead_len_nom_mm  = 0.45;
        p.lead_len_tol_mm  = 0.12;
        p.lead_wid_nom_mm  = 0.40;
        p.lead_wid_tol_mm  = 0.08;
        break;
    case IpcPackageArchetype::ConnectorTht:
        p.pin_count        = 10;
        p.conn_rows        = 2;
        p.pitch_mm         = 2.54;
        p.row_pitch_mm     = 2.54;
        p.body_w_mm        = 5.08;
        p.body_h_mm        = 12.70;
        p.body_z_mm        = 8.50;
        p.lead_wid_nom_mm  = 0.64;  // 0.64mm square post -> diag ~0.90mm
        p.lead_wid_tol_mm  = 0.05;
        p.add_shield_pegs  = false;
        break;
    case IpcPackageArchetype::ConnectorSmd:
        p.pin_count        = 12;
        p.conn_rows        = 1;
        p.pitch_mm         = 1.00;
        p.row_pitch_mm     = 2.00;
        p.body_w_mm        = 5.20;
        p.body_h_mm        = 14.00;
        p.body_z_mm        = 2.60;
        p.lead_span_nom_mm = 5.80;
        p.lead_span_tol_mm = 0.15;
        p.lead_len_nom_mm  = 1.10;
        p.lead_len_tol_mm  = 0.10;
        p.lead_wid_nom_mm  = 0.50;
        p.lead_wid_tol_mm  = 0.05;
        p.add_shield_pegs  = true;
        break;
    case IpcPackageArchetype::IrregularPad:
        p.irregular_style  = IrregularPadStyle::CastellatedModule;
        p.pin_count        = 16;
        p.pitch_mm         = 1.50;
        p.body_w_mm        = 14.00;
        p.body_h_mm        = 16.00;
        p.body_z_mm        = 2.80;
        p.lead_len_nom_mm  = 1.80;
        p.lead_wid_nom_mm  = 0.90;
        p.slot_length_mm   = 1.80;
        p.slot_width_mm    = 0.80;
        break;
    }
    return p;
}

std::set<std::string> ParseExcludedBgaBallsSpec(std::string_view spec, int max_rows, int max_cols)
{
    std::set<std::string> out;
    if (spec.empty())
        return out;

    const int rowLim = std::clamp(max_rows > 0 ? max_rows : 32, 1, 64);
    const int colLim = std::clamp(max_cols > 0 ? max_cols : 32, 1, 64);

    auto parseBallCoord = [&](std::string_view tok, int& outRow, int& outCol) -> bool
    {
        while (!tok.empty() && std::isspace(static_cast<unsigned char>(tok.front()))) tok.remove_prefix(1);
        while (!tok.empty() && std::isspace(static_cast<unsigned char>(tok.back()))) tok.remove_suffix(1);
        if (!tok.empty() && (tok.front() == '-' || tok.front() == '!'))
            tok.remove_prefix(1);
        if (tok.size() < 2 || tok.size() > 5)
            return false;

        std::string rowAlpha;
        std::size_t idx = 0;
        while (idx < tok.size() && std::isalpha(static_cast<unsigned char>(tok[idx])))
        {
            rowAlpha.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(tok[idx]))));
            ++idx;
        }
        if (rowAlpha.empty() || rowAlpha.size() > 2 || idx == tok.size())
            return false;

        int col = 0;
        for (; idx < tok.size(); ++idx)
        {
            if (!std::isdigit(static_cast<unsigned char>(tok[idx])))
                return false;
            col = col * 10 + (tok[idx] - '0');
        }
        if (col < 1 || col > 64)
            return false;

        int matchedRow = -1;
        for (int r = 0; r < 64; ++r)
        {
            if (FormatJedecBgaRowLabel(r) == rowAlpha)
            {
                matchedRow = r;
                break;
            }
        }
        if (matchedRow < 0)
            return false;

        outRow = matchedRow;
        outCol = col;
        return true;
    };

    std::size_t pos = 0;
    while (pos < spec.size())
    {
        while (pos < spec.size() &&
               (spec[pos] == ',' || spec[pos] == ';' || std::isspace(static_cast<unsigned char>(spec[pos]))))
        {
            ++pos;
        }
        if (pos >= spec.size())
            break;

        std::size_t end = pos;
        while (end < spec.size() &&
               spec[end] != ',' && spec[end] != ';' && !std::isspace(static_cast<unsigned char>(spec[end])))
        {
            ++end;
        }

        std::string_view item = spec.substr(pos, end - pos);
        pos                   = end;

        std::size_t sepPos = item.find(':');
        std::size_t sepLen = 1;
        if (sepPos == std::string_view::npos)
        {
            sepPos = item.find("..");
            sepLen = 2;
        }
        if (sepPos == std::string_view::npos)
        {
            const std::size_t dashPos = item.find('-', 1);
            if (dashPos != std::string_view::npos)
            {
                sepPos = dashPos;
                sepLen = 1;
            }
        }

        if (sepPos != std::string_view::npos)
        {
            int r1 = 0, c1 = 0, r2 = 0, c2 = 0;
            if (parseBallCoord(item.substr(0, sepPos), r1, c1) &&
                parseBallCoord(item.substr(sepPos + sepLen), r2, c2))
            {
                const int rLo = std::max(0, std::min(r1, r2));
                const int rHi = std::min(rowLim - 1, std::max(r1, r2));
                const int cLo = std::max(1, std::min(c1, c2));
                const int cHi = std::min(colLim, std::max(c1, c2));
                for (int r = rLo; r <= rHi; ++r)
                {
                    const std::string rl = FormatJedecBgaRowLabel(r);
                    for (int c = cLo; c <= cHi; ++c)
                        out.insert(rl + std::to_string(c));
                }
            }
        }
        else
        {
            int r = 0, c = 0;
            if (parseBallCoord(item, r, c) && r < rowLim && c <= colLim)
            {
                out.insert(FormatJedecBgaRowLabel(r) + std::to_string(c));
            }
        }
    }
    return out;
}

IpcFootprintResult ComputeIpc7351Footprint(const IpcFootprintParams& raw)
{
    IpcFootprintResult res;
    res.ipc_density_code    = DensityCode(raw.density);
    res.courtyard_excess_mm = DensityCourtyardExcess(raw.density, raw.archetype);
    res.body_w_mm           = std::clamp(raw.body_w_mm, 0.30, 120.0);
    res.body_h_mm           = std::clamp(raw.body_h_mm, 0.30, 120.0);
    res.body_z_mm           = std::clamp(raw.body_z_mm, 0.20, 40.0);
    res.mount_type          = "SMD";

    const double pitch   = std::clamp(raw.pitch_mm > 0.05 ? raw.pitch_mm : 0.50, 0.25, 10.0);
    const double fabTol  = std::clamp(raw.fab_tol_mm, 0.0, 0.25);
    const double plcTol  = std::clamp(raw.place_tol_mm, 0.0, 0.25);
    const double smMarg  = std::clamp(raw.solder_mask_margin_mm, -0.15, 0.20);
    const double spRatio = std::clamp(raw.solder_paste_ratio, -0.35, 0.10);
    const double rratio  = (raw.revision == IpcStandardRevision::IPC_7351A) ? 0.15 : 0.25;

    const FilletGoals fg = LookupIpcFilletGoals(raw.archetype, raw.density, pitch, res.body_w_mm);
    res.fillet_toe_mm    = fg.jt;
    res.fillet_heel_mm   = fg.jh;
    res.fillet_side_mm   = fg.js;

    auto applyManualOverride = [&](double& padL, double& padW)
    {
        if (raw.override_pad_l_mm > 0.08) padL = RoundStep(raw.override_pad_l_mm, 0.01);
        if (raw.override_pad_w_mm > 0.08) padW = RoundStep(raw.override_pad_w_mm, 0.01);
    };

    auto appendThermalPadAndVias = [&](int perimPins)
    {
        if (!raw.has_exposed_pad || raw.ep_w_mm < 0.40 || raw.ep_h_mm < 0.40)
            return;

        const std::string epNum = raw.ep_pad_number.empty()
                                      ? std::to_string(perimPins + 1)
                                      : raw.ep_pad_number;
        const double epW = std::min(raw.ep_w_mm, std::max(0.60, res.body_w_mm - 0.60));
        const double epH = std::min(raw.ep_h_mm, std::max(0.60, res.body_h_mm - 0.60));

        // Copper + Mask main EP pad (paste suppressed when segmented stencil grid > 1x1)
        const int gx = std::clamp(raw.ep_paste_grid_x, 1, 4);
        const int gy = std::clamp(raw.ep_paste_grid_y, 1, 4);
        const bool segPaste = (gx > 1 || gy > 1);

        IpcComputedPad ep;
        ep.number                = epNum;
        ep.pad_type              = "smd";
        ep.shape                 = "rect";
        ep.x_mm                  = 0.0;
        ep.y_mm                  = 0.0;
        ep.w_mm                  = RoundStep(epW, 0.01);
        ep.h_mm                  = RoundStep(epH, 0.01);
        ep.solder_mask_margin_mm = smMarg;
        ep.copper_only_no_paste  = segPaste;
        res.pads.push_back(ep);

        // IPC-7351 / IPC-7525 segmented paste windows (~60-70% coverage to prevent voiding/floating)
        if (segPaste)
        {
            const double cov   = std::clamp(raw.ep_paste_coverage, 0.45, 0.85);
            const double scale = std::sqrt(cov);
            const double gapX  = std::max(0.20, (epW * (1.0 - scale)) / static_cast<double>(gx + 1));
            const double gapY  = std::max(0.20, (epH * (1.0 - scale)) / static_cast<double>(gy + 1));
            const double cellW = RoundStep(std::max(0.25, (epW - gapX * (gx + 1)) / gx), 0.01);
            const double cellH = RoundStep(std::max(0.25, (epH - gapY * (gy + 1)) / gy), 0.01);
            for (int r = 0; r < gy; ++r)
            {
                const double py = -epH * 0.5 + gapY + cellH * 0.5 + r * (cellH + gapY);
                for (int c = 0; c < gx; ++c)
                {
                    const double px = -epW * 0.5 + gapX + cellW * 0.5 + c * (cellW + gapX);
                    IpcComputedPad ap;
                    ap.number              = "";
                    ap.pad_type            = "smd";
                    ap.shape               = "roundrect";
                    ap.x_mm                = RoundStep(px, 0.01);
                    ap.y_mm                = RoundStep(py, 0.01);
                    ap.w_mm                = cellW;
                    ap.h_mm                = cellH;
                    ap.roundrect_rratio    = 0.15;
                    ap.paste_only_aperture = true;
                    res.pads.push_back(ap);
                }
            }
        }

        // Thermal stitching via array on same pad number (JEDEC/IPC-7093)
        if (raw.thermal_via_rows > 0 && raw.thermal_via_cols > 0)
        {
            const int    vr    = std::clamp(raw.thermal_via_rows, 1, 5);
            const int    vc    = std::clamp(raw.thermal_via_cols, 1, 5);
            const double drill = std::clamp(raw.thermal_via_drill_mm, 0.15, 0.60);
            const double dia   = std::max(drill + 0.20, std::clamp(raw.thermal_via_dia_mm, 0.35, 1.00));
            const double spanX = std::max(0.0, epW - dia - 0.35);
            const double spanY = std::max(0.0, epH - dia - 0.35);
            for (int r = 0; r < vr; ++r)
            {
                const double vy = (vr == 1) ? 0.0 : (-spanY * 0.5 + spanY * r / (vr - 1));
                for (int c = 0; c < vc; ++c)
                {
                    const double vx = (vc == 1) ? 0.0 : (-spanX * 0.5 + spanX * c / (vc - 1));
                    IpcComputedPad via;
                    via.number                = epNum;
                    via.pad_type              = "thru_hole";
                    via.shape                 = "circle";
                    via.x_mm                  = RoundStep(vx, 0.01);
                    via.y_mm                  = RoundStep(vy, 0.01);
                    via.w_mm                  = dia;
                    via.h_mm                  = dia;
                    via.drill_mm              = drill;
                    via.solder_mask_margin_mm = 0.0;
                    res.pads.push_back(via);
                    ++res.thermal_via_count;
                }
            }
        }
    };

    double maxX = res.body_w_mm * 0.5;
    double maxY = res.body_h_mm * 0.5;

    switch (raw.archetype)
    {
    case IpcPackageArchetype::SOP_SOIC:
    case IpcPackageArchetype::TSSOP:
    {
        res.package_family = std::string(lixteen::contracts::kPkgFamSoicTssop);
        const int n       = std::clamp(((raw.pin_count + 1) / 2) * 2, 4, 64);
        const int perSide = n / 2;
        double padL = 0.0, padW = 0.0, spanC = 0.0;
        ComputeIpcRssPad(raw.lead_span_nom_mm, raw.lead_span_tol_mm,
                         raw.lead_len_nom_mm, raw.lead_len_tol_mm,
                         raw.lead_wid_nom_mm, raw.lead_wid_tol_mm,
                         fabTol, plcTol, fg,
                         res.z_max_mm, res.g_min_mm, res.x_max_mm,
                         padL, padW, spanC);
        applyManualOverride(padL, padW);

        // Guard anti-bridging minimum clearance between adjacent fine-pitch pads
        if (padW > pitch - 0.14)
        {
            const double clamped = RoundStep(std::max(0.14, pitch - 0.14), 0.01);
            res.warnings.push_back("IPC 焊盘宽度已自动收敛至 " + FmtNum(clamped, 2) +
                                   " mm 以满足最小阻焊桥/间距要求");
            padW = clamped;
        }
        res.pad_length_mm      = padL;
        res.pad_width_mm       = padW;
        res.pad_center_span_mm = spanC;
        res.min_pad_gap_mm     = std::max(0.0, pitch - padW);
        res.solder_mask_dam_mm = res.min_pad_gap_mm - 2.0 * smMarg;

        const double rowX  = RoundStep(spanC * 0.5, 0.01);
        const double spanY = static_cast<double>(perSide - 1) * pitch;
        if (res.body_h_mm < spanY + padW + 0.30)
            res.body_h_mm = RoundStep(spanY + padW + 0.60, 0.05);

        for (int i = 0; i < perSide; ++i)
        {
            const double py = RoundStep(-spanY * 0.5 + i * pitch, 0.01);
            res.pads.push_back({std::to_string(i + 1), "smd", "roundrect",
                                -rowX, py, padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
        }
        for (int i = 0; i < perSide; ++i)
        {
            const double py = RoundStep(spanY * 0.5 - i * pitch, 0.01);
            res.pads.push_back({std::to_string(perSide + i + 1), "smd", "roundrect",
                                rowX, py, padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
        }
        res.signal_pad_count = n;
        appendThermalPadAndVias(n);

        maxX = std::max(res.body_w_mm * 0.5, rowX + padL * 0.5);
        maxY = std::max(res.body_h_mm * 0.5, spanY * 0.5 + padW * 0.5);

        const std::string pfx = (raw.archetype == IpcPackageArchetype::TSSOP) ? "TSSOP-" : "SOIC-";
        res.resolved_name = raw.custom_name.empty()
                                ? (pfx + std::to_string(n) + (raw.has_exposed_pad ? "-1EP_" : "_") +
                                   FmtCompactDim(res.body_w_mm) + "x" + FmtCompactDim(res.body_h_mm) +
                                   "mm_P" + FmtCompactDim(pitch) + "mm_" + res.ipc_density_code)
                                : SanitizeFileStem(raw.custom_name);
        break;
    }

    case IpcPackageArchetype::QFN_DFN:
    {
        res.package_family = std::string(lixteen::contracts::kPkgFamQfnQfp);
        const bool hasExplicitRectPins = (raw.pins_horizontal > 0 || raw.pins_vertical > 0);
        const bool isDfn = !hasExplicitRectPins && (raw.pin_count <= 10 && (raw.pin_count % 4 != 0));
        int        nx    = 0;
        int        ny    = 0;
        int        n     = 0;
        if (isDfn)
        {
            n = std::clamp(((raw.pin_count + 1) / 2) * 2, 2, 24);
        }
        else if (hasExplicitRectPins)
        {
            nx = raw.pins_horizontal;
            ny = raw.pins_vertical;
            if (nx > 0 && ny <= 0)
                ny = (raw.pin_count > 2 * nx) ? ((raw.pin_count - 2 * nx + 1) / 2) : nx;
            else if (ny > 0 && nx <= 0)
                nx = (raw.pin_count > 2 * ny) ? ((raw.pin_count - 2 * ny + 1) / 2) : ny;
            nx = std::clamp(nx, 1, 128);
            ny = std::clamp(ny, 1, 128);
            n  = 2 * (nx + ny);
        }
        else
        {
            n  = std::clamp(((raw.pin_count + 3) / 4) * 4, 8, 128);
            nx = n / 4;
            ny = n / 4;
        }

        if (!isDfn && hasExplicitRectPins)
        {
            const double reqSpanX = static_cast<double>(std::max(0, nx - 1)) * pitch;
            const double reqSpanY = static_cast<double>(std::max(0, ny - 1)) * pitch;
            if (res.body_w_mm < reqSpanX + 0.60)
                res.body_w_mm = RoundStep(reqSpanX + 1.00, 0.05);
            if (res.body_h_mm < reqSpanY + 0.60)
                res.body_h_mm = RoundStep(reqSpanY + 1.00, 0.05);
        }

        double padL = 0.0, padW = 0.0, spanCX = 0.0;
        const bool untouchedSopDefaultSpan =
            hasExplicitRectPins && std::abs(raw.lead_span_nom_mm - 6.00) < 1e-6 &&
            std::abs(res.body_w_mm - 6.00) > 0.20;
        const double leadSpanX = (!untouchedSopDefaultSpan && raw.lead_span_nom_mm > 0.5)
                                     ? raw.lead_span_nom_mm
                                     : res.body_w_mm;
        ComputeIpcRssPad(leadSpanX, raw.lead_span_tol_mm,
                         raw.lead_len_nom_mm, raw.lead_len_tol_mm,
                         raw.lead_wid_nom_mm, raw.lead_wid_tol_mm,
                         fabTol, plcTol, fg,
                         res.z_max_mm, res.g_min_mm, res.x_max_mm,
                         padL, padW, spanCX);
        applyManualOverride(padL, padW);

        if (padW > pitch - 0.14)
        {
            padW = RoundStep(std::max(0.14, pitch - 0.14), 0.01);
            res.warnings.push_back("QFN/DFN 细间距焊盘宽度已自动收敛避免桥连");
        }
        res.pad_length_mm      = padL;
        res.pad_width_mm       = padW;
        res.pad_center_span_mm = spanCX;
        res.min_pad_gap_mm     = std::max(0.0, pitch - padW);
        res.solder_mask_dam_mm = res.min_pad_gap_mm - 2.0 * smMarg;

        const double edgeX = RoundStep(spanCX * 0.5, 0.01);
        if (isDfn)
        {
            const int perSide = n / 2;
            const double span = (perSide - 1) * pitch;
            for (int i = 0; i < perSide; ++i)
            {
                const double py = RoundStep(-span * 0.5 + i * pitch, 0.01);
                res.pads.push_back({std::to_string(i + 1), "smd", "roundrect",
                                    -edgeX, py, padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
            }
            for (int i = 0; i < perSide; ++i)
            {
                const double py = RoundStep(span * 0.5 - i * pitch, 0.01);
                res.pads.push_back({std::to_string(perSide + i + 1), "smd", "roundrect",
                                    edgeX, py, padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
            }
            maxX = std::max(res.body_w_mm * 0.5, edgeX + padL * 0.5);
            maxY = std::max(res.body_h_mm * 0.5, span * 0.5 + padW * 0.5);
        }
        else
        {
            // Strict JEDEC CCW perimeter 1..N (left ny -> bottom nx -> right ny -> top nx)
            const double spanX = static_cast<double>(std::max(0, nx - 1)) * pitch;
            const double spanY = static_cast<double>(std::max(0, ny - 1)) * pitch;
            const double leadSpanY = (raw.lead_span_y_nom_mm > 0.5) ? raw.lead_span_y_nom_mm : res.body_h_mm;
            double       edgeY     = edgeX;
            if (std::abs(leadSpanY - leadSpanX) > 0.02 || std::abs(res.body_h_mm - res.body_w_mm) > 0.05)
            {
                double dummyZ, dummyG, dummyX, dummyL, dummyW, spanCY;
                ComputeIpcRssPad(leadSpanY, raw.lead_span_tol_mm,
                                 raw.lead_len_nom_mm, raw.lead_len_tol_mm,
                                 raw.lead_wid_nom_mm, raw.lead_wid_tol_mm,
                                 fabTol, plcTol, fg,
                                 dummyZ, dummyG, dummyX, dummyL, dummyW, spanCY);
                edgeY = RoundStep(spanCY * 0.5, 0.01);
            }
            int pinIdx = 1;
            for (int k = 0; k < ny; ++k, ++pinIdx)
            {
                const double offY = RoundStep(-spanY * 0.5 + k * pitch, 0.01);
                res.pads.push_back({std::to_string(pinIdx), "smd", "roundrect", -edgeX, offY, padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
            }
            for (int k = 0; k < nx; ++k, ++pinIdx)
            {
                const double offX = RoundStep(-spanX * 0.5 + k * pitch, 0.01);
                res.pads.push_back({std::to_string(pinIdx), "smd", "roundrect", offX, edgeY, padW, padL, 0.0, 0.0, rratio, smMarg, spRatio});
            }
            for (int k = 0; k < ny; ++k, ++pinIdx)
            {
                const double offY = RoundStep(spanY * 0.5 - k * pitch, 0.01);
                res.pads.push_back({std::to_string(pinIdx), "smd", "roundrect", edgeX, offY, padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
            }
            for (int k = 0; k < nx; ++k, ++pinIdx)
            {
                const double offX = RoundStep(spanX * 0.5 - k * pitch, 0.01);
                res.pads.push_back({std::to_string(pinIdx), "smd", "roundrect", offX, -edgeY, padW, padL, 0.0, 0.0, rratio, smMarg, spRatio});
            }
            maxX = std::max({res.body_w_mm * 0.5, edgeX + padL * 0.5, spanX * 0.5 + padW * 0.5});
            maxY = std::max({res.body_h_mm * 0.5, edgeY + padL * 0.5, spanY * 0.5 + padW * 0.5});
        }

        res.signal_pad_count = n;
        appendThermalPadAndVias(n);

        const std::string pfx = isDfn ? "DFN-" : "QFN-";
        res.resolved_name = raw.custom_name.empty()
                                ? (pfx + std::to_string(n) + (raw.has_exposed_pad ? "-1EP_" : "_") +
                                   FmtCompactDim(res.body_w_mm) + "x" + FmtCompactDim(res.body_h_mm) +
                                   "mm_P" + FmtCompactDim(pitch) + "mm_" + res.ipc_density_code)
                                : SanitizeFileStem(raw.custom_name);
        break;
    }

    case IpcPackageArchetype::QFP_LQFP:
    {
        res.package_family = std::string(lixteen::contracts::kPkgFamQfnQfp);
        const bool hasExplicitRectPins = (raw.pins_horizontal > 0 || raw.pins_vertical > 0);
        int        nx                  = 0;
        int        ny                  = 0;
        int        n                   = 0;
        if (hasExplicitRectPins)
        {
            nx = raw.pins_horizontal;
            ny = raw.pins_vertical;
            if (nx > 0 && ny <= 0)
                ny = (raw.pin_count > 2 * nx) ? ((raw.pin_count - 2 * nx + 1) / 2) : nx;
            else if (ny > 0 && nx <= 0)
                nx = (raw.pin_count > 2 * ny) ? ((raw.pin_count - 2 * ny + 1) / 2) : ny;
            nx = std::clamp(nx, 1, 256);
            ny = std::clamp(ny, 1, 256);
            n  = 2 * (nx + ny);
        }
        else
        {
            n  = std::clamp(((raw.pin_count + 3) / 4) * 4, 16, 256);
            nx = n / 4;
            ny = n / 4;
        }

        const double spanX = static_cast<double>(std::max(0, nx - 1)) * pitch;
        const double spanY = static_cast<double>(std::max(0, ny - 1)) * pitch;
        if (hasExplicitRectPins)
        {
            if (res.body_w_mm < spanX + 1.00)
                res.body_w_mm = RoundStep(spanX + 1.50, 0.10);
            if (res.body_h_mm < spanY + 1.00)
                res.body_h_mm = RoundStep(spanY + 1.50, 0.10);
        }

        const bool isAsymmetricQfp = hasExplicitRectPins || (std::abs(res.body_h_mm - res.body_w_mm) > 0.05);
        const double leadSpanX = (!isAsymmetricQfp)
                                     ? raw.lead_span_nom_mm
                                     : ((raw.lead_span_nom_mm > res.body_w_mm + 0.40) ? raw.lead_span_nom_mm
                                                                                      : (res.body_w_mm + 2.00));
        double padL = 0.0, padW = 0.0, spanCX = 0.0;
        ComputeIpcRssPad(leadSpanX, raw.lead_span_tol_mm,
                         raw.lead_len_nom_mm, raw.lead_len_tol_mm,
                         raw.lead_wid_nom_mm, raw.lead_wid_tol_mm,
                         fabTol, plcTol, fg,
                         res.z_max_mm, res.g_min_mm, res.x_max_mm,
                         padL, padW, spanCX);
        applyManualOverride(padL, padW);

        if (padW > pitch - 0.14)
        {
            padW = RoundStep(std::max(0.14, pitch - 0.14), 0.01);
            res.warnings.push_back("LQFP 细间距焊盘宽度已自动收敛以满足最小间距");
        }
        res.pad_length_mm      = padL;
        res.pad_width_mm       = padW;
        res.pad_center_span_mm = spanCX;
        res.min_pad_gap_mm     = std::max(0.0, pitch - padW);
        res.solder_mask_dam_mm = res.min_pad_gap_mm - 2.0 * smMarg;

        const double edgeX = RoundStep(spanCX * 0.5, 0.01);
        double       edgeY = edgeX;
        if (isAsymmetricQfp)
        {
            const double gullOverhang = std::max(1.20, leadSpanX - res.body_w_mm);
            const double leadSpanY    = (raw.lead_span_y_nom_mm > res.body_h_mm + 0.40)
                                            ? raw.lead_span_y_nom_mm
                                            : (res.body_h_mm + gullOverhang);
            double dummyZ, dummyG, dummyX, dummyL, dummyW, spanCY;
            ComputeIpcRssPad(leadSpanY, raw.lead_span_tol_mm,
                             raw.lead_len_nom_mm, raw.lead_len_tol_mm,
                             raw.lead_wid_nom_mm, raw.lead_wid_tol_mm,
                             fabTol, plcTol, fg,
                             dummyZ, dummyG, dummyX, dummyL, dummyW, spanCY);
            edgeY = RoundStep(spanCY * 0.5, 0.01);
        }

        int pinIdx = 1;
        for (int k = 0; k < ny; ++k, ++pinIdx)
        {
            const double offY = RoundStep(-spanY * 0.5 + k * pitch, 0.01);
            res.pads.push_back({std::to_string(pinIdx), "smd", "roundrect", -edgeX, offY, padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
        }
        for (int k = 0; k < nx; ++k, ++pinIdx)
        {
            const double offX = RoundStep(-spanX * 0.5 + k * pitch, 0.01);
            res.pads.push_back({std::to_string(pinIdx), "smd", "roundrect", offX, edgeY, padW, padL, 0.0, 0.0, rratio, smMarg, spRatio});
        }
        for (int k = 0; k < ny; ++k, ++pinIdx)
        {
            const double offY = RoundStep(spanY * 0.5 - k * pitch, 0.01);
            res.pads.push_back({std::to_string(pinIdx), "smd", "roundrect", edgeX, offY, padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
        }
        for (int k = 0; k < nx; ++k, ++pinIdx)
        {
            const double offX = RoundStep(spanX * 0.5 - k * pitch, 0.01);
            res.pads.push_back({std::to_string(pinIdx), "smd", "roundrect", offX, -edgeY, padW, padL, 0.0, 0.0, rratio, smMarg, spRatio});
        }
        res.signal_pad_count = n;
        appendThermalPadAndVias(n);

        maxX = std::max({res.body_w_mm * 0.5, edgeX + padL * 0.5, spanX * 0.5 + padW * 0.5});
        maxY = std::max({res.body_h_mm * 0.5, edgeY + padL * 0.5, spanY * 0.5 + padW * 0.5});
        res.resolved_name = raw.custom_name.empty()
                                ? ("LQFP-" + std::to_string(n) + (raw.has_exposed_pad ? "-1EP_" : "_") +
                                   FmtCompactDim(res.body_w_mm) + "x" + FmtCompactDim(res.body_h_mm) +
                                   "mm_P" + FmtCompactDim(pitch) + "mm_" + res.ipc_density_code)
                                : SanitizeFileStem(raw.custom_name);
        break;
    }

    case IpcPackageArchetype::BGA:
    {
        res.package_family = std::string(lixteen::contracts::kPkgFamQfnQfp);
        const int    rows   = std::clamp(raw.bga_rows, 2, 32);
        const int    cols   = std::clamp(raw.bga_cols, 2, 32);
        const double pitchX = pitch;
        const double pitchY = (raw.row_pitch_mm > 0.1) ? raw.row_pitch_mm : pitch;
        const double ballD  = std::clamp(raw.lead_wid_nom_mm > 0.1 ? raw.lead_wid_nom_mm : pitch * 0.55, 0.15, 1.20);

        // IPC-7351B/C Table 3-17 collapsible solder ball pad reduction (~20% nominal for NSMD)
        double factor = raw.bga_solder_mask_defined ? 0.92 : 0.80;
        if (raw.density == IpcDensityLevel::Least) factor -= 0.04;
        else if (raw.density == IpcDensityLevel::Most) factor += 0.04;
        double padD = RoundStep(ballD * factor, 0.01);
        if (raw.override_pad_w_mm > 0.08) padD = RoundStep(raw.override_pad_w_mm, 0.01);
        if (padD > std::min(pitchX, pitchY) - 0.14)
        {
            padD = RoundStep(std::max(0.14, std::min(pitchX, pitchY) - 0.14), 0.01);
            res.warnings.push_back("BGA 球焊盘直径已自动收敛以保留安全出线与阻焊间隙");
        }

        const double effSm = raw.bga_solder_mask_defined ? -0.04 : std::max(0.04, smMarg);
        res.pad_length_mm      = padD;
        res.pad_width_mm       = padD;
        res.x_max_mm           = padD;
        res.pad_center_span_mm = (cols - 1) * pitchX;
        res.z_max_mm           = res.pad_center_span_mm + padD;
        res.g_min_mm           = std::max(0.0, pitchX - padD);
        res.min_pad_gap_mm     = std::max(0.0, std::min(pitchX, pitchY) - padD);
        res.solder_mask_dam_mm = res.min_pad_gap_mm - 2.0 * std::max(0.0, effSm);

        const double spanX = (cols - 1) * pitchX;
        const double spanY = (rows - 1) * pitchY;
        if (res.body_w_mm < spanX + ballD + 0.30) res.body_w_mm = RoundStep(spanX + ballD + 0.60, 0.10);
        if (res.body_h_mm < spanY + ballD + 0.30) res.body_h_mm = RoundStep(spanY + ballD + 0.60, 0.10);

        const int                   ring          = std::clamp(raw.bga_perimeter_rows, 0, std::min(rows, cols) / 2);
        const std::set<std::string> excludedBalls = ParseExcludedBgaBallsSpec(raw.excluded_balls, rows, cols);
        for (int r = 0; r < rows; ++r)
        {
            const std::string rowLbl = FormatJedecBgaRowLabel(r);
            const double      py     = RoundStep(-spanY * 0.5 + r * pitchY, 0.01);
            for (int c = 0; c < cols; ++c)
            {
                if (ring > 0 && r >= ring && r < rows - ring && c >= ring && c < cols - ring)
                    continue;
                const std::string ballName = rowLbl + std::to_string(c + 1);
                if (!excludedBalls.empty() && excludedBalls.count(ballName) > 0)
                    continue;
                const double px = RoundStep(-spanX * 0.5 + c * pitchX, 0.01);
                res.pads.push_back({ballName, "smd", "circle",
                                    px, py, padD, padD, 0.0, 0.0, 0.0, effSm, spRatio});
                ++res.signal_pad_count;
            }
        }
        maxX = std::max(res.body_w_mm * 0.5, spanX * 0.5 + padD * 0.5);
        maxY = std::max(res.body_h_mm * 0.5, spanY * 0.5 + padD * 0.5);
        res.resolved_name = raw.custom_name.empty()
                                ? ("BGA-" + std::to_string(res.signal_pad_count) + "_" +
                                   std::to_string(cols) + "x" + std::to_string(rows) + "_" +
                                   FmtCompactDim(res.body_w_mm) + "x" + FmtCompactDim(res.body_h_mm) +
                                   "mm_P" + FmtCompactDim(pitchX) + "mm_" + res.ipc_density_code)
                                : SanitizeFileStem(raw.custom_name);
        break;
    }

    case IpcPackageArchetype::Chip2Pin:
    {
        res.package_family = std::string(lixteen::contracts::kPkgFamChip);
        double padL = 0.0, padW = 0.0, spanC = 0.0;
        const double lNom = raw.lead_span_nom_mm > 0.2 ? raw.lead_span_nom_mm : res.body_w_mm;
        const double wNom = raw.lead_wid_nom_mm > 0.1 ? raw.lead_wid_nom_mm : res.body_h_mm;
        ComputeIpcRssPad(lNom, raw.lead_span_tol_mm,
                         raw.lead_len_nom_mm, raw.lead_len_tol_mm,
                         wNom, raw.lead_wid_tol_mm,
                         fabTol, plcTol, fg,
                         res.z_max_mm, res.g_min_mm, res.x_max_mm,
                         padL, padW, spanC);
        applyManualOverride(padL, padW);

        res.pad_length_mm      = padL;
        res.pad_width_mm       = padW;
        res.pad_center_span_mm = spanC;
        res.min_pad_gap_mm     = std::max(0.0, spanC - padL);
        res.solder_mask_dam_mm = res.min_pad_gap_mm - 2.0 * smMarg;

        const double px = RoundStep(spanC * 0.5, 0.01);
        res.pads.push_back({"1", "smd", "roundrect", -px, 0.0, padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
        res.pads.push_back({"2", "smd", "roundrect",  px, 0.0, padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
        res.signal_pad_count = 2;

        maxX = std::max(res.body_w_mm * 0.5, px + padL * 0.5);
        maxY = std::max(res.body_h_mm * 0.5, padW * 0.5);
        res.resolved_name = raw.custom_name.empty()
                                ? ("Chip_" + FmtCompactDim(res.body_w_mm) + "x" +
                                   FmtCompactDim(res.body_h_mm) + "mm_" + res.ipc_density_code)
                                : SanitizeFileStem(raw.custom_name);
        break;
    }

    case IpcPackageArchetype::SOT_SOD:
    {
        res.package_family = std::string(lixteen::contracts::kPkgFamSotSod);
        const int n = (raw.pin_count <= 2) ? 2 : (raw.pin_count <= 3 ? 3 : (raw.pin_count <= 5 ? 5 : 6));
        double padL = 0.0, padW = 0.0, spanC = 0.0;
        ComputeIpcRssPad(raw.lead_span_nom_mm, raw.lead_span_tol_mm,
                         raw.lead_len_nom_mm, raw.lead_len_tol_mm,
                         raw.lead_wid_nom_mm, raw.lead_wid_tol_mm,
                         fabTol, plcTol, fg,
                         res.z_max_mm, res.g_min_mm, res.x_max_mm,
                         padL, padW, spanC);
        applyManualOverride(padL, padW);

        res.pad_length_mm      = padL;
        res.pad_width_mm       = padW;
        res.pad_center_span_mm = spanC;
        const double rx = RoundStep(spanC * 0.5, 0.01);

        if (n == 2)
        {
            res.pads.push_back({"1", "smd", "roundrect", -rx, 0.0, padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
            res.pads.push_back({"2", "smd", "roundrect",  rx, 0.0, padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
            res.min_pad_gap_mm = std::max(0.0, spanC - padL);
        }
        else if (n == 3)
        {
            res.pads.push_back({"1", "smd", "roundrect", -rx, -pitch, padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
            res.pads.push_back({"2", "smd", "roundrect", -rx,  pitch, padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
            res.pads.push_back({"3", "smd", "roundrect",  rx,  0.0,   padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
            res.min_pad_gap_mm = std::max(0.0, 2.0 * pitch - padW);
        }
        else
        {
            res.pads.push_back({"1", "smd", "roundrect", -rx, -pitch, padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
            res.pads.push_back({"2", "smd", "roundrect", -rx,  0.0,   padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
            res.pads.push_back({"3", "smd", "roundrect", -rx,  pitch, padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
            res.pads.push_back({"4", "smd", "roundrect",  rx,  pitch, padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
            if (n == 5)
            {
                res.pads.push_back({"5", "smd", "roundrect", rx, -pitch, padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
            }
            else
            {
                res.pads.push_back({"5", "smd", "roundrect", rx,  0.0,   padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
                res.pads.push_back({"6", "smd", "roundrect", rx, -pitch, padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
            }
            res.min_pad_gap_mm = std::max(0.0, pitch - padW);
        }
        res.solder_mask_dam_mm = res.min_pad_gap_mm - 2.0 * smMarg;
        res.signal_pad_count   = n;
        maxX = std::max(res.body_w_mm * 0.5, rx + padL * 0.5);
        maxY = std::max(res.body_h_mm * 0.5, pitch + padW * 0.5);
        res.resolved_name = raw.custom_name.empty()
                                ? ((n == 2 ? "SOD-" : "SOT-23-") + std::to_string(n) + "_P" +
                                   FmtCompactDim(pitch) + "mm_" + res.ipc_density_code)
                                : SanitizeFileStem(raw.custom_name);
        break;
    }

    case IpcPackageArchetype::ConnectorTht:
    {
        // IPC-2222A/B Level A/B/C through-hole sizing
        res.package_family = std::string(lixteen::contracts::kPkgFamConnector);
        res.mount_type     = "THT";
        const int    rows   = std::clamp(raw.conn_rows, 1, 2);
        const int    total  = std::clamp(raw.pin_count, rows, 128);
        const int    cols   = std::max(1, (total + rows - 1) / rows);
        const double rPitch = (raw.row_pitch_mm > 0.2) ? raw.row_pitch_mm : pitch;

        const double pinDiaMax = std::clamp(raw.lead_wid_nom_mm + raw.lead_wid_tol_mm, 0.30, 3.00);
        // Square post diagonal approximation if lead_wid looks like 0.64mm standard header post
        const double effLeadDia = (pinDiaMax >= 0.58 && pinDiaMax <= 0.72) ? (pinDiaMax * 1.414) : pinDiaMax;
        const double holeAdd    = (raw.density == IpcDensityLevel::Most) ? 0.25
                                                                         : (raw.density == IpcDensityLevel::Least ? 0.15 : 0.20);
        const double ringMin    = (raw.density == IpcDensityLevel::Most) ? 0.40
                                                                         : (raw.density == IpcDensityLevel::Least ? 0.25 : 0.32);
        double drill = (raw.tht_drill_override_mm > 0.2)
                           ? RoundStep(raw.tht_drill_override_mm, 0.05)
                           : CeilStep(effLeadDia + holeAdd, 0.05);
        double padDia = RoundStep(drill + 2.0 * ringMin, 0.05);
        if (raw.override_pad_w_mm > drill + 0.20) padDia = RoundStep(raw.override_pad_w_mm, 0.05);
        if (padDia > pitch - 0.25)
        {
            padDia = RoundStep(std::max(drill + 0.30, pitch - 0.25), 0.05);
            res.warnings.push_back("通孔焊盘外径已按引脚间距微调以保证安全绝缘间距");
        }

        res.pad_length_mm      = padDia;
        res.pad_width_mm       = padDia;
        res.x_max_mm           = padDia;
        res.pad_center_span_mm = (rows == 2) ? rPitch : 0.0;
        res.min_pad_gap_mm     = std::max(0.0, pitch - padDia);
        res.solder_mask_dam_mm = res.min_pad_gap_mm - 2.0 * smMarg;

        const double spanY = (cols - 1) * pitch;
        const double spanX = (rows - 1) * rPitch;
        if (res.body_h_mm < spanY + pitch) res.body_h_mm = RoundStep(spanY + pitch, 0.10);
        if (res.body_w_mm < spanX + pitch) res.body_w_mm = RoundStep(spanX + pitch, 0.10);

        int idx = 1;
        for (int c = 0; c < cols && idx <= total; ++c)
        {
            const double py = RoundStep(-spanY * 0.5 + c * pitch, 0.01);
            for (int r = 0; r < rows && idx <= total; ++r)
            {
                const double px = RoundStep(-spanX * 0.5 + r * rPitch, 0.01);
                res.pads.push_back({std::to_string(idx), "thru_hole", (idx == 1 ? "rect" : "oval"),
                                    px, py, padDia, padDia, drill, 0.0, 0.0, smMarg, 0.0});
                ++idx;
                ++res.signal_pad_count;
            }
        }
        if (raw.add_shield_pegs)
        {
            const double pegY = RoundStep(spanY * 0.5 + pitch * 0.85, 0.01);
            res.pads.push_back({"SH", "thru_hole", "circle", 0.0, -pegY, 2.20, 2.20, 1.40, 0.0, 0.0, smMarg, 0.0});
            res.pads.push_back({"SH", "thru_hole", "circle", 0.0,  pegY, 2.20, 2.20, 1.40, 0.0, 0.0, smMarg, 0.0});
            maxY = std::max(maxY, pegY + 1.10);
        }

        maxX = std::max(res.body_w_mm * 0.5, spanX * 0.5 + padDia * 0.5);
        maxY = std::max({maxY, res.body_h_mm * 0.5, spanY * 0.5 + padDia * 0.5});
        res.resolved_name = raw.custom_name.empty()
                                ? ("Conn_THT_" + std::to_string(rows) + "x" + std::to_string(cols) +
                                   "_P" + FmtCompactDim(pitch) + "mm_" + res.ipc_density_code)
                                : SanitizeFileStem(raw.custom_name);
        break;
    }

    case IpcPackageArchetype::ConnectorSmd:
    {
        res.package_family = std::string(lixteen::contracts::kPkgFamConnector);
        const int    rows   = std::clamp(raw.conn_rows, 1, 2);
        const int    total  = std::clamp(raw.pin_count, 2, 128);
        const int    cols   = std::max(1, (total + rows - 1) / rows);
        double padL = 0.0, padW = 0.0, spanC = 0.0;
        ComputeIpcRssPad(raw.lead_span_nom_mm, raw.lead_span_tol_mm,
                         raw.lead_len_nom_mm, raw.lead_len_tol_mm,
                         raw.lead_wid_nom_mm, raw.lead_wid_tol_mm,
                         fabTol, plcTol, fg,
                         res.z_max_mm, res.g_min_mm, res.x_max_mm,
                         padL, padW, spanC);
        applyManualOverride(padL, padW);

        if (padW > pitch - 0.14) padW = RoundStep(std::max(0.14, pitch - 0.14), 0.01);
        res.pad_length_mm      = padL;
        res.pad_width_mm       = padW;
        res.pad_center_span_mm = (rows == 2) ? spanC : 0.0;
        res.min_pad_gap_mm     = std::max(0.0, pitch - padW);
        res.solder_mask_dam_mm = res.min_pad_gap_mm - 2.0 * smMarg;

        const double spanY = (cols - 1) * pitch;
        if (res.body_h_mm < spanY + 2.0) res.body_h_mm = RoundStep(spanY + 2.4, 0.10);

        if (rows == 1)
        {
            const double padX = RoundStep(-res.body_w_mm * 0.5 - padL * 0.25, 0.01);
            for (int i = 0; i < total; ++i)
            {
                const double py = RoundStep(-spanY * 0.5 + i * pitch, 0.01);
                res.pads.push_back({std::to_string(i + 1), "smd", "roundrect",
                                    padX, py, padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
                ++res.signal_pad_count;
            }
            maxX = std::max(res.body_w_mm * 0.5, std::abs(padX) + padL * 0.5);
        }
        else
        {
            const double rx = RoundStep(spanC * 0.5, 0.01);
            int idx = 1;
            for (int c = 0; c < cols && idx <= total; ++c)
            {
                const double py = RoundStep(-spanY * 0.5 + c * pitch, 0.01);
                res.pads.push_back({std::to_string(idx++), "smd", "roundrect",
                                    -rx, py, padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
                ++res.signal_pad_count;
                if (idx <= total)
                {
                    res.pads.push_back({std::to_string(idx++), "smd", "roundrect",
                                        rx, py, padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
                    ++res.signal_pad_count;
                }
            }
            maxX = std::max(res.body_w_mm * 0.5, rx + padL * 0.5);
        }

        if (raw.add_shield_pegs)
        {
            const double mpY = RoundStep(res.body_h_mm * 0.5 + 0.45, 0.01);
            res.pads.push_back({"MP", "smd", "roundrect", 0.0, -mpY, 2.00, 1.40, 0.0, 0.0, 0.15, smMarg, spRatio});
            res.pads.push_back({"MP", "smd", "roundrect", 0.0,  mpY, 2.00, 1.40, 0.0, 0.0, 0.15, smMarg, spRatio});
            maxY = std::max(maxY, mpY + 0.70);
        }

        maxY = std::max({maxY, res.body_h_mm * 0.5, spanY * 0.5 + padW * 0.5});
        res.resolved_name = raw.custom_name.empty()
                                ? ("Conn_SMD_" + std::to_string(rows) + "x" + std::to_string(cols) +
                                   "_P" + FmtCompactDim(pitch) + "mm_" + res.ipc_density_code)
                                : SanitizeFileStem(raw.custom_name);
        break;
    }

    case IpcPackageArchetype::IrregularPad:
    {
        res.package_family = std::string(lixteen::contracts::kPkgFamConnector);
        double padL = RoundStep(std::max(0.60, raw.override_pad_l_mm > 0.1 ? raw.override_pad_l_mm : raw.lead_len_nom_mm), 0.01);
        double padW = RoundStep(std::max(0.35, raw.override_pad_w_mm > 0.1 ? raw.override_pad_w_mm : raw.lead_wid_nom_mm), 0.01);
        res.pad_length_mm = padL;
        res.pad_width_mm  = padW;

        if (raw.irregular_style == IrregularPadStyle::CastellatedModule)
        {
            // Half-hole castellated stamp-hole wireless/MCU module (left + right rows)
            const int    n       = std::clamp(((raw.pin_count + 1) / 2) * 2, 6, 80);
            const int    perSide = n / 2;
            const double spanY   = (perSide - 1) * pitch;
            if (res.body_h_mm < spanY + 2.0) res.body_h_mm = RoundStep(spanY + 2.4, 0.20);
            const double edgeX   = RoundStep(res.body_w_mm * 0.5, 0.01);
            res.pad_center_span_mm = res.body_w_mm;
            res.z_max_mm           = res.body_w_mm + padL;
            res.g_min_mm           = std::max(0.20, res.body_w_mm - padL);
            res.x_max_mm           = padW;
            res.min_pad_gap_mm     = std::max(0.0, pitch - padW);
            res.solder_mask_dam_mm = res.min_pad_gap_mm - 2.0 * smMarg;

            for (int i = 0; i < perSide; ++i)
            {
                const double py = RoundStep(-spanY * 0.5 + i * pitch, 0.01);
                res.pads.push_back({std::to_string(i + 1), "smd", "roundrect",
                                    -edgeX, py, padL, padW, 0.0, 0.0, 0.20, smMarg, spRatio});
            }
            for (int i = 0; i < perSide; ++i)
            {
                const double py = RoundStep(spanY * 0.5 - i * pitch, 0.01);
                res.pads.push_back({std::to_string(perSide + i + 1), "smd", "roundrect",
                                    edgeX, py, padL, padW, 0.0, 0.0, 0.20, smMarg, spRatio});
            }
            res.signal_pad_count = n;
            maxX = edgeX + padL * 0.5;
            maxY = std::max(res.body_h_mm * 0.5, spanY * 0.5 + padW * 0.5);
            res.resolved_name = raw.custom_name.empty()
                                    ? ("Module_Castellated-" + std::to_string(n) + "_" +
                                       FmtCompactDim(res.body_w_mm) + "x" + FmtCompactDim(res.body_h_mm) +
                                       "mm_P" + FmtCompactDim(pitch) + "mm_" + res.ipc_density_code)
                                    : SanitizeFileStem(raw.custom_name);
        }
        else if (raw.irregular_style == IrregularPadStyle::DShapePowerTab)
        {
            // Custom KiCad polygon D-shaped chamfered thermal/power tab + 2 symmetrical leads
            const double hw = padL * 0.5;
            const double hh = padW * 0.5;
            const double ch = std::min(hw, hh) * 0.45;
            IpcComputedPad dpad;
            dpad.number                = "1";
            dpad.pad_type              = "smd";
            dpad.shape                 = "custom";
            dpad.x_mm                  = -res.body_w_mm * 0.25;
            dpad.y_mm                  = 0.0;
            dpad.w_mm                  = 0.40;
            dpad.h_mm                  = 0.40;
            dpad.solder_mask_margin_mm = smMarg;
            dpad.solder_paste_ratio    = spRatio;
            dpad.custom_poly_mm        = {
                {-hw, -hh}, {hw - ch, -hh}, {hw, -hh + ch},
                {hw, hh - ch}, {hw - ch, hh}, {-hw, hh}
            };
            res.pads.push_back(dpad);
            res.pads.push_back({"2", "smd", "roundrect", res.body_w_mm * 0.35, -pitch * 0.5,
                                padL * 0.65, padW * 0.55, 0.0, 0.0, rratio, smMarg, spRatio});
            res.pads.push_back({"3", "smd", "roundrect", res.body_w_mm * 0.35,  pitch * 0.5,
                                padL * 0.65, padW * 0.55, 0.0, 0.0, rratio, smMarg, spRatio});
            res.signal_pad_count   = 3;
            res.min_pad_gap_mm     = std::max(0.20, pitch - padW * 0.55);
            res.solder_mask_dam_mm = res.min_pad_gap_mm - 2.0 * smMarg;
            maxX = std::max(res.body_w_mm * 0.5, res.body_w_mm * 0.35 + padL * 0.40);
            maxY = std::max(res.body_h_mm * 0.5, std::max(hh, pitch * 0.5 + padW * 0.30));
            res.resolved_name = raw.custom_name.empty()
                                    ? ("Custom_DTab_" + FmtCompactDim(res.body_w_mm) + "x" +
                                       FmtCompactDim(res.body_h_mm) + "mm_" + res.ipc_density_code)
                                    : SanitizeFileStem(raw.custom_name);
        }
        else if (raw.irregular_style == IrregularPadStyle::LShapeStepped)
        {
            // Custom KiCad polygon L-shaped stepped power MOSFET / inductor tab
            const double w1 = std::max(1.20, padL);
            const double h1 = std::max(1.20, padW);
            IpcComputedPad lpad;
            lpad.number                = "1";
            lpad.pad_type              = "smd";
            lpad.shape                 = "custom";
            lpad.x_mm                  = -res.body_w_mm * 0.15;
            lpad.y_mm                  = 0.0;
            lpad.w_mm                  = 0.50;
            lpad.h_mm                  = 0.50;
            lpad.solder_mask_margin_mm = smMarg;
            lpad.solder_paste_ratio    = spRatio;
            lpad.custom_poly_mm        = {
                {-w1 * 0.5, -h1 * 0.5},
                { w1 * 0.5, -h1 * 0.5},
                { w1 * 0.5,  0.0},
                { 0.0,       0.0},
                { 0.0,       h1 * 0.5},
                {-w1 * 0.5,  h1 * 0.5}
            };
            res.pads.push_back(lpad);
            res.pads.push_back({"2", "smd", "roundrect", res.body_w_mm * 0.35, -h1 * 0.25,
                                padL * 0.55, padW * 0.40, 0.0, 0.0, rratio, smMarg, spRatio});
            res.pads.push_back({"3", "smd", "roundrect", res.body_w_mm * 0.35,  h1 * 0.25,
                                padL * 0.55, padW * 0.40, 0.0, 0.0, rratio, smMarg, spRatio});
            res.signal_pad_count   = 3;
            res.min_pad_gap_mm     = 0.30;
            res.solder_mask_dam_mm = 0.20;
            maxX = std::max(res.body_w_mm * 0.5, res.body_w_mm * 0.35 + padL * 0.35);
            maxY = std::max(res.body_h_mm * 0.5, h1 * 0.55);
            res.resolved_name = raw.custom_name.empty()
                                    ? ("Custom_LStep_" + FmtCompactDim(res.body_w_mm) + "x" +
                                       FmtCompactDim(res.body_h_mm) + "mm_" + res.ipc_density_code)
                                    : SanitizeFileStem(raw.custom_name);
        }
        else
        {
            // SlottedShield: oval slotted PTH mechanical shield tabs + SMD signal row
            const int    sigN  = std::clamp(raw.pin_count, 2, 24);
            const double spanY = (sigN - 1) * pitch;
            const double slotL = std::clamp(raw.slot_length_mm, 0.80, 4.00);
            const double slotW = std::clamp(raw.slot_width_mm, 0.40, 2.00);
            const double shY   = RoundStep(std::max(res.body_h_mm * 0.5, spanY * 0.5 + 1.40), 0.05);

            for (int i = 0; i < sigN; ++i)
            {
                const double py = RoundStep(-spanY * 0.5 + i * pitch, 0.01);
                res.pads.push_back({std::to_string(i + 1), "smd", "roundrect",
                                    -res.body_w_mm * 0.45, py, padL, padW, 0.0, 0.0, rratio, smMarg, spRatio});
                ++res.signal_pad_count;
            }
            // Slotted oval shield pads (KiCad oval drill)
            res.pads.push_back({"SH", "thru_hole", "oval", 0.0, -shY, slotL + 0.70, slotW + 0.70,
                                slotL, slotW, 0.0, smMarg, 0.0});
            res.pads.push_back({"SH", "thru_hole", "oval", 0.0,  shY, slotL + 0.70, slotW + 0.70,
                                slotL, slotW, 0.0, smMarg, 0.0});

            res.min_pad_gap_mm     = std::max(0.0, pitch - padW);
            res.solder_mask_dam_mm = res.min_pad_gap_mm - 2.0 * smMarg;
            maxX = std::max(res.body_w_mm * 0.5, res.body_w_mm * 0.45 + padL * 0.5);
            maxY = std::max(res.body_h_mm * 0.5, shY + (slotW + 0.70) * 0.5);
            res.resolved_name = raw.custom_name.empty()
                                    ? ("Custom_SlotShield-" + std::to_string(sigN) + "_P" +
                                       FmtCompactDim(pitch) + "mm_" + res.ipc_density_code)
                                    : SanitizeFileStem(raw.custom_name);
        }
        break;
    }
    }

    if (res.solder_mask_dam_mm < 0.075 && res.min_pad_gap_mm > 0.0)
    {
        res.warnings.push_back("相邻焊盘阻焊桥余量仅 " + FmtNum(res.solder_mask_dam_mm, 3) +
                               " mm（常规工艺建议 >= 0.08 mm，细间距器件可采用开窗连片或缩减阻焊扩展）");
    }

    // IPC-7351 courtyard rounded strictly outward to 0.05 mm manufacturing grid
    res.crtyd_w_mm = CeilStep(2.0 * (maxX + res.courtyard_excess_mm), 0.05);
    res.crtyd_h_mm = CeilStep(2.0 * (maxY + res.courtyard_excess_mm), 0.05);
    res.ok         = !res.pads.empty();
    return res;
}

std::string FormatIpc7351KiCadMod(const IpcFootprintParams& params,
                                  const IpcFootprintResult& result,
                                  std::string_view          model_3d_uri)
{
    const std::string fpName = result.resolved_name.empty() ? "Lixteen_IPC7351" : result.resolved_name;
    const std::string descr  = params.description.empty()
                                   ? ("Lixteen EDA IPC-7351 (" + result.ipc_density_code + ") " + fpName)
                                   : params.description;

    std::ostringstream ss;
    ss << "(footprint \"" << EscapeSexpr(fpName) << "\"\n"
       << "\t(version 20241229)\n"
       << "\t(generator \"lixteen_ipc7351_wizard\")\n"
       << "\t(generator_version \"10.0\")\n"
       << "\t(layer \"F.Cu\")\n"
       << "\t(descr \"" << EscapeSexpr(descr) << "\")\n"
       << "\t(tags \"IPC-7351 " << result.ipc_density_code << " " << result.package_family << "\")\n";

    const bool   isSmallChip = (result.crtyd_w_mm <= 3.1 && result.crtyd_h_mm <= 2.2);
    const double refSize     = isSmallChip ? 0.60 : 0.80;
    const double refThick    = isSmallChip ? 0.10 : 0.12;
    const double refY = RoundStep(-(result.crtyd_h_mm * 0.5 + (isSmallChip ? 0.55 : 0.75)), 0.05);
    const double valY = RoundStep(result.crtyd_h_mm * 0.5 + (isSmallChip ? 0.55 : 0.75), 0.05);
    ss << "\t(property \"Reference\" \"REF**\" (at 0 " << FmtNum(refY) << " 0) (layer \"F.SilkS\")\n"
       << "\t\t(effects (font (size " << FmtNum(refSize) << " " << FmtNum(refSize) << ") (thickness " << FmtNum(refThick) << ")))\n\t)\n"
       << "\t(property \"Value\" \"" << EscapeSexpr(fpName) << "\" (at 0 " << FmtNum(valY) << " 0) (layer \"F.Fab\")\n"
       << "\t\t(effects (font (size " << FmtNum(refSize) << " " << FmtNum(refSize) << ") (thickness " << FmtNum(refThick) << ")))\n\t)\n"
       << "\t(attr " << (result.mount_type == "THT" ? "through_hole" : "smd") << ")\n";

    // F.Fab body outline with Pin-1 chamfer (crisp 0.08 mm fabrication line)
    const double bx   = RoundStep(result.body_w_mm * 0.5, 0.01);
    const double by   = RoundStep(result.body_h_mm * 0.5, 0.01);
    const double cham = std::clamp(std::min(bx, by) * 0.28, 0.20, 1.00);
    ss << "\t(fp_poly\n\t\t(pts"
       << " (xy " << FmtNum(-bx + cham) << " " << FmtNum(-by) << ")"
       << " (xy " << FmtNum(bx) << " " << FmtNum(-by) << ")"
       << " (xy " << FmtNum(bx) << " " << FmtNum(by) << ")"
       << " (xy " << FmtNum(-bx) << " " << FmtNum(by) << ")"
       << " (xy " << FmtNum(-bx) << " " << FmtNum(-by + cham) << ")"
       << ")\n\t\t(stroke (width 0.08) (type solid)) (fill no) (layer \"F.Fab\")\n\t)\n";

    // F.SilkS fine 0.10 mm outline positioned safely outside body/pads (>= 0.15 mm clearance) + Pin-1 dot
    const double sx = RoundStep(bx + 0.15, 0.01);
    const double sy = RoundStep(by + 0.15, 0.01);
    if (params.archetype == IpcPackageArchetype::SOP_SOIC ||
        params.archetype == IpcPackageArchetype::TSSOP ||
        params.archetype == IpcPackageArchetype::SOT_SOD ||
        params.archetype == IpcPackageArchetype::Chip2Pin)
    {
        // Horizontal top/bottom fine silkscreen bars clear of left/right pads
        const double barX = std::max(0.20, bx - 0.18);
        ss << "\t(fp_line (start " << FmtNum(-barX) << " " << FmtNum(-sy)
           << ") (end " << FmtNum(barX) << " " << FmtNum(-sy)
           << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n"
           << "\t(fp_line (start " << FmtNum(-barX) << " " << FmtNum(sy)
           << ") (end " << FmtNum(barX) << " " << FmtNum(sy)
           << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n";
    }
    else if (params.archetype == IpcPackageArchetype::QFN_DFN ||
             params.archetype == IpcPackageArchetype::QFP_LQFP)
    {
        // Corner L-fiducials outside pad corners (0.10 mm fine silk, zero silk-on-pad DRC!)
        const double cx = RoundStep(result.crtyd_w_mm * 0.5 - 0.12, 0.01);
        const double cy = RoundStep(result.crtyd_h_mm * 0.5 - 0.12, 0.01);
        const double tk = std::clamp(std::min(cx, cy) * 0.16, 0.25, 0.70);
        auto corner = [&](double sgnX, double sgnY)
        {
            const double px = sgnX * cx;
            const double py = sgnY * cy;
            ss << "\t(fp_line (start " << FmtNum(px) << " " << FmtNum(py)
               << ") (end " << FmtNum(px - sgnX * tk) << " " << FmtNum(py)
               << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n"
               << "\t(fp_line (start " << FmtNum(px) << " " << FmtNum(py)
               << ") (end " << FmtNum(px) << " " << FmtNum(py - sgnY * tk)
               << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n";
        };
        corner(1.0, -1.0);
        corner(1.0, 1.0);
        corner(-1.0, 1.0);
    }
    else
    {
        ss << "\t(fp_rect (start " << FmtNum(-sx) << " " << FmtNum(-sy)
           << ") (end " << FmtNum(sx) << " " << FmtNum(sy)
           << ") (stroke (width 0.10) (type solid)) (fill no) (layer \"F.SilkS\"))\n";
    }

    // Crisp Pin-1 orientation marker dot outside top-left courtyard corner (for >2 pin packages)
    if (result.signal_pad_count >= 3 || params.archetype != IpcPackageArchetype::Chip2Pin)
    {
        const double dotX = RoundStep(-result.crtyd_w_mm * 0.5 - 0.24, 0.01);
        const double dotY = RoundStep(-result.crtyd_h_mm * 0.5 + 0.30, 0.01);
        ss << "\t(fp_circle (center " << FmtNum(dotX) << " " << FmtNum(dotY)
           << ") (end " << FmtNum(dotX + 0.15) << " " << FmtNum(dotY)
           << ") (stroke (width 0.10) (type solid)) (fill yes) (layer \"F.SilkS\"))\n";
    }

    // F.CrtYd strict IPC-7351 assembly courtyard
    const double cyW = RoundStep(result.crtyd_w_mm * 0.5, 0.05);
    const double cyH = RoundStep(result.crtyd_h_mm * 0.5, 0.05);
    ss << "\t(fp_rect (start " << FmtNum(-cyW) << " " << FmtNum(-cyH)
       << ") (end " << FmtNum(cyW) << " " << FmtNum(cyH)
       << ") (stroke (width 0.05) (type solid)) (fill no) (layer \"F.CrtYd\"))\n";

    // Emit pads
    for (const auto& pad : result.pads)
    {
        ss << "\t(pad \"" << EscapeSexpr(pad.number) << "\" " << pad.pad_type << " " << pad.shape
           << " (at " << FmtNum(pad.x_mm) << " " << FmtNum(pad.y_mm) << ")"
           << " (size " << FmtNum(pad.w_mm) << " " << FmtNum(pad.h_mm) << ")";

        if (pad.pad_type == "thru_hole" || pad.pad_type == "np_thru_hole")
        {
            if (pad.drill_slot_y_mm > 0.05)
                ss << " (drill oval " << FmtNum(pad.drill_mm) << " " << FmtNum(pad.drill_slot_y_mm) << ")";
            else if (pad.drill_mm > 0.05)
                ss << " (drill " << FmtNum(pad.drill_mm) << ")";
            ss << " (layers \"*.Cu\" \"*.Mask\")";
        }
        else if (pad.paste_only_aperture)
        {
            ss << " (layers \"F.Paste\")";
        }
        else if (pad.copper_only_no_paste)
        {
            ss << " (layers \"F.Cu\" \"F.Mask\")";
        }
        else
        {
            ss << " (layers \"F.Cu\" \"F.Paste\" \"F.Mask\")";
        }

        if (pad.shape == "roundrect" && pad.roundrect_rratio > 0.0)
            ss << " (roundrect_rratio " << FmtNum(pad.roundrect_rratio, 3) << ")";

        if (!pad.paste_only_aperture && std::abs(pad.solder_mask_margin_mm) > 1e-4)
            ss << " (solder_mask_margin " << FmtNum(pad.solder_mask_margin_mm, 4) << ")";

        if (!pad.paste_only_aperture && !pad.copper_only_no_paste && std::abs(pad.solder_paste_ratio) > 1e-4)
            ss << " (solder_paste_margin_ratio " << FmtNum(pad.solder_paste_ratio, 4) << ")";

        if (pad.shape == "custom" && pad.custom_poly_mm.size() >= 3)
        {
            ss << "\n\t\t(options (clearance outline) (anchor rect))\n"
               << "\t\t(primitives (gr_poly (pts";
            for (const auto& pt : pad.custom_poly_mm)
                ss << " (xy " << FmtNum(pt.first) << " " << FmtNum(pt.second) << ")";
            ss << ") (width 0) (fill yes)))\n\t";
        }
        ss << ")\n";
    }

    if (!model_3d_uri.empty())
    {
        ss << "\t(model \"" << EscapeSexpr(model_3d_uri) << "\"\n"
           << "\t\t(offset (xyz 0 0 0))\n"
           << "\t\t(scale (xyz 1 1 1))\n"
           << "\t\t(rotate (xyz 0 0 0))\n"
           << "\t)\n";
    }
    ss << "\t(embedded_fonts no)\n)\n";
    return ss.str();
}

// Keep catalog-specific geometry out of the user-configurable IPC wizard.
std::string stock::ConnectorStep(std::string_view stem, bool usb, int pins, double pitch)
{
    StepAp214Builder b(stem);
    if (usb)
    {
        b.AddBox(-4.47, -3.65, 0, 4.47, 3.65, usbShell, 0.78, 0.80, 0.84, "SHELL");
        for (double x : {-4.32, 4.32})
            for (double y : {2.05, -1.65})
                b.AddBox(x - 0.25, y - 0.50, -1.60, x + 0.25, y + 0.50, 0,
                         0.78, 0.80, 0.84, "SHIELD_TAB");
    }
    else
    {
        const double half = 0.5 * std::max(2, pins) * pitch;
        const double r = postWidth / 2;
        b.AddBox(-1.27, -half, 0, 1.27, half, headerBase, 0.13, 0.14, 0.16, "HOUSING");
        for (int pin = 0; pin < pins; ++pin)
        {
            const double y = (pins * 0.5 - 0.5 - pin) * pitch;
            b.AddBox(-r, y - r, postBottom, r, y + r, postTop, 0.88, 0.71, 0.24, "PIN_POST");
        }
    }
    return b.Finish();
}

std::string SynthesizeIpc7351StepAp214(const IpcFootprintParams& params,
                                       const IpcFootprintResult& result)
{
    StepAp214Builder b(result.resolved_name.empty() ? "Lixteen_IPC7351" : result.resolved_name);

    const double bw = std::max(0.40, result.body_w_mm);
    const double bh = std::max(0.40, result.body_h_mm);
    const double bz = std::max(0.25, result.body_z_mm);

    if (params.archetype == IpcPackageArchetype::BGA)
    {
        const double ballMax = std::max(0.08, std::min(0.45, bz * 0.35));
        const double ballMin = std::min(0.15, ballMax);
        const double ballH   = std::clamp(result.pad_width_mm * 0.78, ballMin, ballMax);
        const double bodyH  = std::max(0.20, bz - ballH);
        const double subTop = ballH + bodyH * 0.30;
        const double topZ   = ballH + bodyH;
        // Dark green BGA substrate + matte black epoxy mold cap (total seating-plane height == bz)
        b.AddBox(-bw * 0.5, -bh * 0.5, ballH, bw * 0.5, bh * 0.5, subTop, 0.10, 0.34, 0.18, "SUBSTRATE");
        b.AddBox(-bw * 0.48, -bh * 0.48, subTop, bw * 0.48, bh * 0.48, topZ, 0.14, 0.15, 0.17, "MOLD_BODY");
        // Pin-1 white fiducial marker flush on top-left (+Y is top in 3D when -Y is top in PCB!)
        b.AddBox(-bw * 0.40, bh * 0.30, topZ - 0.01, -bw * 0.28, bh * 0.42, topZ + 0.01, 0.90, 0.92, 0.94, "PIN1_MARK");
        // Solder balls (metallic silver cubes/octagonal approximations watertight in AP214)
        for (const auto& pad : result.pads)
        {
            const double r = std::max(0.08, pad.w_mm * 0.46);
            b.AddBox(pad.x_mm - r, -pad.y_mm - r, 0.0, pad.x_mm + r, -pad.y_mm + r, ballH, 0.80, 0.82, 0.85, "SOLDER_BALL");
        }
    }
    else if (params.archetype == IpcPackageArchetype::Chip2Pin)
    {
        const double termW = std::clamp(bw * 0.22, 0.15, 0.80);
        // Ceramic body
        b.AddBox(-(bw * 0.5 - termW), -bh * 0.5, 0.02, bw * 0.5 - termW, bh * 0.5, bz, 0.62, 0.44, 0.24, "CERAMIC_BODY");
        // Left & right metallic end-caps
        b.AddBox(-bw * 0.5, -bh * 0.5, 0.0, -(bw * 0.5 - termW), bh * 0.5, bz, 0.82, 0.84, 0.86, "TERM_1");
        b.AddBox(bw * 0.5 - termW, -bh * 0.5, 0.0, bw * 0.5, bh * 0.5, bz, 0.82, 0.84, 0.86, "TERM_2");
    }
    else if (params.archetype == IpcPackageArchetype::ConnectorTht)
    {
        // Black nylon shroud housing
        b.AddBox(-bw * 0.5, -bh * 0.5, 0.0, bw * 0.5, bh * 0.5, std::min(bz * 0.45, 3.0), 0.14, 0.15, 0.17, "HOUSING");
        // Gold-plated header posts
        for (const auto& pad : result.pads)
        {
            const double hr = std::clamp(pad.drill_mm * 0.34, 0.18, 0.50);
            b.AddBox(pad.x_mm - hr, -pad.y_mm - hr, -2.50, pad.x_mm + hr, -pad.y_mm + hr, bz, 0.88, 0.72, 0.24, "PIN_POST");
        }
    }
    else
    {
        // Standard Epoxy IC / QFN / QFP / SOP / Castellated Module
        const double standoff = (params.archetype == IpcPackageArchetype::QFN_DFN ||
                                 params.archetype == IpcPackageArchetype::IrregularPad)
                                    ? 0.02
                                    : 0.12;
        const bool isModule = (params.archetype == IpcPackageArchetype::IrregularPad &&
                               params.irregular_style == IrregularPadStyle::CastellatedModule);
        if (isModule)
        {
            b.AddBox(-bw * 0.5, -bh * 0.5, 0.0, bw * 0.5, bh * 0.5, 0.80, 0.08, 0.36, 0.18, "MODULE_PCB");
            b.AddBox(-bw * 0.40, -bh * 0.36, 0.80, bw * 0.40, bh * 0.36, bz, 0.78, 0.80, 0.82, "RF_SHIELD");
        }
        else
        {
            b.AddBox(-bw * 0.5, -bh * 0.5, standoff, bw * 0.5, bh * 0.5, bz, 0.15, 0.16, 0.18, "IC_BODY");
            const double mk = std::clamp(std::min(bw, bh) * 0.12, 0.25, 0.90);
            b.AddBox(-bw * 0.5 + mk * 0.6, bh * 0.5 - mk * 1.6, bz,
                     -bw * 0.5 + mk * 1.6, bh * 0.5 - mk * 0.6, bz + 0.03,
                     0.88, 0.90, 0.92, "PIN1_MARK");
        }

        // Metallic leads matching every SMD signal pad (capped at 128 leads to keep STEP compact)
        int leadCount = 0;
        for (const auto& pad : result.pads)
        {
            if (pad.paste_only_aperture || pad.pad_type != "smd") continue;
            if (pad.number == params.ep_pad_number || (std::abs(pad.x_mm) < 1e-3 && std::abs(pad.y_mm) < 1e-3))
                continue;
            if (++leadCount > 128) break;

            const double lw = std::max(0.12, pad.w_mm * 0.82);
            const double lh = std::max(0.12, pad.h_mm * 0.82);
            const double lt = std::clamp(bz * 0.18, 0.10, 0.30);
            // Foot on board
            b.AddBox(pad.x_mm - lw * 0.5, -pad.y_mm - lh * 0.5, 0.0,
                     pad.x_mm + lw * 0.5, -pad.y_mm + lh * 0.5, lt,
                     0.82, 0.84, 0.86, "LEAD");

            // Gull-wing riser shoulder for SOP / TSSOP / QFP / SOT
            if (params.archetype == IpcPackageArchetype::SOP_SOIC ||
                params.archetype == IpcPackageArchetype::TSSOP ||
                params.archetype == IpcPackageArchetype::QFP_LQFP ||
                params.archetype == IpcPackageArchetype::SOT_SOD)
            {
                const double midZ = standoff + (bz - standoff) * 0.52;
                if (std::abs(pad.x_mm) > bw * 0.45)
                {
                    const double sgn = (pad.x_mm >= 0.0) ? 1.0 : -1.0;
                    const double bxEdge = sgn * bw * 0.5;
                    const double rx0 = std::min(bxEdge, pad.x_mm - sgn * lw * 0.25);
                    const double rx1 = std::max(bxEdge, pad.x_mm - sgn * lw * 0.25);
                    if (rx1 - rx0 > 0.05)
                    {
                        b.AddBox(rx0, -pad.y_mm - lh * 0.45, lt, rx1, -pad.y_mm + lh * 0.45, midZ,
                                 0.80, 0.82, 0.85, "LEAD_WING");
                    }
                }
                else if (std::abs(pad.y_mm) > bh * 0.45)
                {
                    const double sgn = ((-pad.y_mm) >= 0.0) ? 1.0 : -1.0;
                    const double byEdge = sgn * bh * 0.5;
                    const double ry0 = std::min(byEdge, -pad.y_mm - sgn * lh * 0.25);
                    const double ry1 = std::max(byEdge, -pad.y_mm - sgn * lh * 0.25);
                    if (ry1 - ry0 > 0.05)
                    {
                        b.AddBox(pad.x_mm - lw * 0.45, ry0, lt, pad.x_mm + lw * 0.45, ry1, midZ,
                                 0.80, 0.82, 0.85, "LEAD_WING");
                    }
                }
            }
        }
    }

    return b.Finish();
}

std::string SynthesizeIpc7351Vrml2(const IpcFootprintParams& params,
                                   const IpcFootprintResult& result)
{
    std::ostringstream os;
    os << "#VRML V2.0 utf8\n"
       << "# Lixteen EDA IPC-7351 Parametric 3D Model: " << result.resolved_name << "\n";

    const double bw = std::max(0.40, result.body_w_mm);
    const double bh = std::max(0.40, result.body_h_mm);
    const double bz = std::max(0.25, result.body_z_mm);

    if (params.archetype == IpcPackageArchetype::Chip2Pin)
    {
        const double termW = std::clamp(bw * 0.22, 0.15, 0.80);
        EmitVrmlBox(os, 0.0, 0.0, bz * 0.5, bw - 2.0 * termW, bh, bz, 0.62, 0.44, 0.24, 0.25);
        EmitVrmlBox(os, -(bw - termW) * 0.5, 0.0, bz * 0.5, termW, bh, bz, 0.82, 0.84, 0.86, 0.70);
        EmitVrmlBox(os,  (bw - termW) * 0.5, 0.0, bz * 0.5, termW, bh, bz, 0.82, 0.84, 0.86, 0.70);
    }
    else if (params.archetype == IpcPackageArchetype::BGA)
    {
        const double ballMax = std::max(0.08, std::min(0.45, bz * 0.35));
        const double ballMin = std::min(0.15, ballMax);
        const double ballH   = std::clamp(result.pad_width_mm * 0.78, ballMin, ballMax);
        const double bodyH = std::max(0.20, bz - ballH);
        EmitVrmlBox(os, 0.0, 0.0, ballH + bodyH * 0.15, bw, bh, bodyH * 0.30, 0.10, 0.34, 0.18, 0.30);
        EmitVrmlBox(os, 0.0, 0.0, ballH + bodyH * 0.65, bw * 0.96, bh * 0.96, bodyH * 0.70, 0.14, 0.15, 0.17, 0.25);
        for (const auto& pad : result.pads)
        {
            const double d = std::max(0.15, pad.w_mm * 0.92);
            EmitVrmlBox(os, pad.x_mm, pad.y_mm, ballH * 0.5, d, d, ballH, 0.80, 0.82, 0.85, 0.75);
        }
    }
    else if (params.archetype == IpcPackageArchetype::ConnectorTht)
    {
        const double hh = std::min(bz * 0.45, 3.0);
        EmitVrmlBox(os, 0.0, 0.0, hh * 0.5, bw, bh, hh, 0.14, 0.15, 0.17, 0.25);
        for (const auto& pad : result.pads)
        {
            const double pw = std::clamp(pad.drill_mm * 0.68, 0.36, 1.00);
            EmitVrmlBox(os, pad.x_mm, pad.y_mm, (bz - 2.50) * 0.5, pw, pw, bz + 2.50, 0.88, 0.72, 0.24, 0.75);
        }
    }
    else
    {
        const double standoff = (params.archetype == IpcPackageArchetype::QFN_DFN) ? 0.02 : 0.12;
        EmitVrmlBox(os, 0.0, 0.0, standoff + (bz - standoff) * 0.5, bw, bh, bz - standoff, 0.15, 0.16, 0.18, 0.28);
        const double mk = std::clamp(std::min(bw, bh) * 0.12, 0.25, 0.90);
        EmitVrmlBox(os, -bw * 0.5 + mk * 1.1, -bh * 0.5 + mk * 1.1, bz + 0.015, mk, mk, 0.03, 0.90, 0.92, 0.94, 0.20);
        for (const auto& pad : result.pads)
        {
            if (pad.paste_only_aperture || pad.pad_type != "smd") continue;
            if (std::abs(pad.x_mm) < 1e-3 && std::abs(pad.y_mm) < 1e-3) continue;
            const double lt = std::clamp(bz * 0.18, 0.10, 0.30);
            EmitVrmlBox(os, pad.x_mm, pad.y_mm, lt * 0.5, pad.w_mm * 0.82, pad.h_mm * 0.82, lt, 0.82, 0.84, 0.86, 0.72);
        }
    }
    return os.str();
}

IpcWriteFootprintOutput WriteIpc7351FootprintAnd3d(
    const IpcFootprintParams&    params,
    const std::filesystem::path& pretty_dir,
    std::string_view             lib_nick,
    const std::filesystem::path& model_dir,
    std::string_view             model_uri_prefix)
{
    IpcWriteFootprintOutput out;
    out.computed = ComputeIpc7351Footprint(params);
    if (!out.computed.ok)
    {
        out.error = out.computed.error.empty() ? "IPC-7351 参数计算失败" : out.computed.error;
        return out;
    }
    if (pretty_dir.empty())
    {
        out.error = "封装库 .pretty 目标目录为空";
        return out;
    }

    std::error_code ec;
    std::filesystem::create_directories(pretty_dir, ec);
    if (ec)
    {
        out.error = "创建 .pretty 目录失败: " + ec.message();
        return out;
    }

    const std::string stem = SanitizeFileStem(out.computed.resolved_name);
    out.footprint_name     = stem;
    out.kicad_fpid         = lib_nick.empty() ? stem : (std::string(lib_nick) + ":" + stem);

    // 1. Write 3D STEP AP214 + VRML 2.0 models
    const std::filesystem::path targetModelDir = model_dir.empty() ? (pretty_dir / "3d") : model_dir;
    std::filesystem::create_directories(targetModelDir, ec);

    out.step_path = targetModelDir / (stem + ".step");
    out.wrl_path  = targetModelDir / (stem + ".wrl");

    const std::string stepBody = SynthesizeIpc7351StepAp214(params, out.computed);
    {
        std::ofstream sfs(out.step_path, std::ios::binary | std::ios::trunc);
        if (!sfs.is_open())
        {
            out.error = "无法写入 STEP 3D 模型文件";
            return out;
        }
        sfs.write(stepBody.data(), static_cast<std::streamsize>(stepBody.size()));
    }

    const std::string wrlBody = SynthesizeIpc7351Vrml2(params, out.computed);
    {
        std::ofstream wfs(out.wrl_path, std::ios::binary | std::ios::trunc);
        if (wfs.is_open())
            wfs.write(wrlBody.data(), static_cast<std::streamsize>(wrlBody.size()));
    }

    std::string modelUri;
    if (!model_uri_prefix.empty())
    {
        modelUri = std::string(model_uri_prefix);
        if (!modelUri.empty() && modelUri.back() != '/') modelUri.push_back('/');
        modelUri += stem + ".step";
    }
    else
    {
        // Use portable absolute forward-slash path so both project & user libraries render 3D immediately
        const std::u8string u8 = out.step_path.generic_u8string();
        modelUri.assign(reinterpret_cast<const char*>(u8.data()), u8.size());
    }

    // 2. Write .kicad_mod linking the real STEP model
    out.mod_path = pretty_dir / (stem + ".kicad_mod");
    const std::string modText = FormatIpc7351KiCadMod(params, out.computed, modelUri);
    {
        std::ofstream mfs(out.mod_path, std::ios::binary | std::ios::trunc);
        if (!mfs.is_open())
        {
            out.error = "无法写入 .kicad_mod 封装文件";
            return out;
        }
        mfs.write(modText.data(), static_cast<std::streamsize>(modText.size()));
    }

    out.ok = true;
    return out;
}

}  // namespace lixteen::library
