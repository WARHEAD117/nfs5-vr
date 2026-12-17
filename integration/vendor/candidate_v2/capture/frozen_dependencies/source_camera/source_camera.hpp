#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
// The older C snapshot header also defines its optional static read sampler;
// an adapter-only translation unit intentionally uses only the data layout.
#include "../scene_audit/scene_snapshot.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

// Pure CPU admission for the hash-identified NFS5 EAGL snapshot protocol.
// No game API, hooks, allocation, OpenXR, recenter or guessed world-unit scale.
namespace nfs5_source {
enum class PassKind {
    Invalid, PerspectiveRigidMain, PerspectiveRigidMirror,
    ZeroOriginPerspectiveCandidate, OrthographicOrNonRigid
};
enum class Reason {
    None, SnapshotIncomplete, SnapshotIncoherent, SourceChanged, InvalidExtent,
    NonFinite, ViewportOutsideTarget, UnsupportedProjection, NonAffineMatrix,
    OrthographicProjection, NonRigidMatrix, HandednessMismatch, UnsupportedPassIdentity,
    NumericRange
};
struct SourceExtent {double width=0,height=0;};
struct SourceCamera {
    PassKind kind=PassKind::Invalid;Reason reason=Reason::SnapshotIncomplete;
    bool pinholeValid=false,inverseValid=false,worldSpaceMeaningful=false;
    // fx/fy/cx/cy in ORIGINAL game pixel coordinates, not eye target coordinates.
    std::array<float,4> pinhole{};
    std::array<double,4> viewport{};
    // Row-major 3x4 affine maps. Source uses x-right/y-up/z-positive-forward.
    // Input is the pre-EAGL-matrix space: world for admitted Main/Mirror; a
    // zero-origin sky candidate can instead mean local environment space.
    std::array<double,12> positiveSourceToInput{},inputToPositiveSource{};
    std::array<double,3> inputOrigin{};
    double determinant=0,orthogonalityError=0;
    std::uint32_t view=0,eagl=0,matrix=0,transformStamp=0,gameFrame=0;
};
inline double scalar(std::uint32_t bits){float f;std::memcpy(&f,&bits,sizeof(f));return f;}
inline bool near(double a,double b,double tolerance=1e-6){return std::abs(a-b)<=tolerance;}
inline bool snapshotCoherent(const SceneSnapshot &s){
    return s.version==1&&s.complete==1&&s.coherent==1&&s.owner&&s.view&&s.eagl&&s.matrix&&
      s.frame_before==s.frame_after&&s.owner==s.owner_after&&s.owner_view==s.view&&
      s.owner_view_after==s.view&&s.active_eagl==s.eagl;
}
inline bool sourceEndsEqual(const SceneSnapshot&a,const SceneSnapshot&b){
    return a.frame_before==b.frame_before&&a.owner==b.owner&&a.view==b.view&&a.eagl==b.eagl&&
      a.matrix==b.matrix&&a.owner_view==b.owner_view&&a.active_eagl==b.active_eagl&&
      a.transform_stamp==b.transform_stamp&&a.view_mode==b.view_mode&&a.mirror_flag==b.mirror_flag&&
      a.update_cursor==b.update_cursor&&a.visibility_stamp==b.visibility_stamp&&
      !std::memcmp(a.matrix_bits,b.matrix_bits,sizeof(a.matrix_bits))&&
      !std::memcmp(a.projection_bits,b.projection_bits,sizeof(a.projection_bits))&&
      !std::memcmp(a.viewport_bits,b.viewport_bits,sizeof(a.viewport_bits))&&
      !std::memcmp(a.view_transform_bits,b.view_transform_bits,sizeof(a.view_transform_bits))&&
      !std::memcmp(a.camera_position_bits,b.camera_position_bits,sizeof(a.camera_position_bits));
}
inline PassKind classifySource(const SceneSnapshot &before,const SceneSnapshot &after,
                               SourceExtent extent,SourceCamera &out){
    out={};
    auto reject=[&](Reason why){out.reason=why;return out.kind;};
    if(before.complete!=1||after.complete!=1)return reject(Reason::SnapshotIncomplete);
    if(!snapshotCoherent(before)||!snapshotCoherent(after))return reject(Reason::SnapshotIncoherent);
    if(!sourceEndsEqual(before,after))return reject(Reason::SourceChanged);
    if(!std::isfinite(extent.width)||!std::isfinite(extent.height)||extent.width<=0||extent.height<=0||
       extent.width>65536||extent.height>65536)return reject(Reason::InvalidExtent);
    double p[16],m[16];
    for(unsigned i=0;i<16;i++){
      p[i]=scalar(before.projection_bits[i]);m[i]=scalar(before.matrix_bits[i]);
      if(!std::isfinite(p[i])||!std::isfinite(m[i]))return reject(Reason::NonFinite);
    }
    for(unsigned i=0;i<4;i++){
      out.viewport[i]=scalar(before.viewport_bits[i]);if(!std::isfinite(out.viewport[i]))return reject(Reason::NonFinite);
    }
    const auto &v=out.viewport;
    // Four float ULPs at the target extent admit ordinary float viewport sums;
    // this is not permission to crop arbitrary out-of-target rectangles.
    const double tolerance=4*std::numeric_limits<float>::epsilon()*(extent.width>extent.height?extent.width:extent.height);
    if(v[0]<=0||v[1]<=0||v[2]<0||v[3]<0||v[0]>extent.width+tolerance||v[1]>extent.height+tolerance||
       v[2]+v[0]>extent.width+tolerance||v[3]+v[1]>extent.height+tolerance)return reject(Reason::ViewportOutsideTarget);
    // The captured engine projection is not a conventional GPU projection:
    // its rasterizer handles positive depth separately. Only the observed
    // diagonal/crop/depth layout is admitted; unknown off-diagonal terms fail.
    for(unsigned i:{1u,2u,3u,4u,6u,7u,11u,12u,13u})if(p[i]!=0)return reject(Reason::UnsupportedProjection);
    if(p[15]!=1||p[0]<=0||p[5]>=0||p[10]>=0)return reject(Reason::UnsupportedProjection);
    if(m[3]!=0||m[7]!=0||m[11]!=0||m[15]!=1)return reject(Reason::NonAffineMatrix);
    if(std::abs(m[12])>1e8||std::abs(m[13])>1e8||std::abs(m[14])>1e8)return reject(Reason::NumericRange);
    double a[3][3];for(unsigned r=0;r<3;r++)for(unsigned c=0;c<3;c++)a[r][c]=m[c*4+r];
    double det=a[0][0]*(a[1][1]*a[2][2]-a[1][2]*a[2][1])-a[0][1]*(a[1][0]*a[2][2]-a[1][2]*a[2][0])+a[0][2]*(a[1][0]*a[2][1]-a[1][1]*a[2][0]);
    out.determinant=det;
    for(unsigned r=0;r<3;r++)for(unsigned c=0;c<3;c++){
      double dot=0;for(unsigned k=0;k<3;k++)dot+=a[r][k]*a[c][k];
      double error=std::abs(dot-(r==c?1.:0.));if(error>out.orthogonalityError)out.orthogonalityError=error;
    }
    out.view=before.view;out.eagl=before.eagl;out.matrix=before.matrix;out.transformStamp=before.transform_stamp;out.gameFrame=before.frame_before;
    const bool perspective=p[10]==-1&&p[14]==0;
    if(!perspective){out.kind=PassKind::OrthographicOrNonRigid;out.reason=Reason::OrthographicProjection;return out.kind;}
    if(out.orthogonalityError>1e-5||std::abs(std::abs(det)-1)>1e-5){
      out.kind=PassKind::OrthographicOrNonRigid;out.reason=Reason::NonRigidMatrix;return out.kind;
    }
    bool mirror=(before.mirror_flag&0x10u)!=0;
    if((mirror&&det<0)||(!mirror&&det>0))return reject(Reason::HandednessMismatch);
    if((mirror&&before.view_mode!=1)||(!mirror&&before.view_mode!=2))return reject(Reason::UnsupportedPassIdentity);
    // Exact executable TL bias: +0.01 at 0x539807..0x53984A via 0x5B27A8.
    // Do NOT add D3D7->D3D11's separate +0.5 raster-center adaptation here.
    double pin[4]={v[0]*.5*p[0],-v[1]*.5*p[5],v[2]+v[0]*.5*(1-p[8])+.01,v[3]+v[1]*.5*(1-p[9])+.01};
    if(pin[0]<1e-4||pin[1]<1e-4||pin[0]>1e8||pin[1]>1e8||std::abs(pin[2])>1e8||std::abs(pin[3])>1e8)return reject(Reason::NumericRange);
    for(unsigned i=0;i<4;i++){if(!std::isfinite(pin[i]))return reject(Reason::NumericRange);out.pinhole[i]=static_cast<float>(pin[i]);}
    // True 3x3 inverse, even though rigidity is required for admission. Using
    // an unchecked transpose would hide small drift and reflection semantics.
    double inv[3][3]={
      {(a[1][1]*a[2][2]-a[1][2]*a[2][1])/det,(a[0][2]*a[2][1]-a[0][1]*a[2][2])/det,(a[0][1]*a[1][2]-a[0][2]*a[1][1])/det},
      {(a[1][2]*a[2][0]-a[1][0]*a[2][2])/det,(a[0][0]*a[2][2]-a[0][2]*a[2][0])/det,(a[0][2]*a[1][0]-a[0][0]*a[1][2])/det},
      {(a[1][0]*a[2][1]-a[1][1]*a[2][0])/det,(a[0][1]*a[2][0]-a[0][0]*a[2][1])/det,(a[0][0]*a[1][1]-a[0][1]*a[1][0])/det}};
    for(unsigned i=0;i<3;i++){
      double origin=0;
      for(unsigned j=0;j<3;j++){
        const double d=j==2?-1.:1.;out.positiveSourceToInput[i*4+j]=inv[i][j]*d;origin-=inv[i][j]*m[12+j];
        out.inputToPositiveSource[i*4+j]=(i==2?-1.:1.)*a[i][j];
      }
      if(!std::isfinite(origin)||std::abs(origin)>1e8)return reject(Reason::NumericRange);
      out.inputOrigin[i]=origin;out.positiveSourceToInput[i*4+3]=origin;
      out.inputToPositiveSource[i*4+3]=(i==2?-1.:1.)*m[12+i];
    }
    const bool zeroOrigin=std::abs(m[12])+std::abs(m[13])+std::abs(m[14])<=1e-6;
    out.kind=zeroOrigin?PassKind::ZeroOriginPerspectiveCandidate:mirror?PassKind::PerspectiveRigidMirror:PassKind::PerspectiveRigidMain;
    out.reason=Reason::None;out.pinholeValid=out.inverseValid=true;out.worldSpaceMeaningful=!zeroOrigin;
    return out.kind;
}
inline bool positiveSourceToInput(const SourceCamera&camera,const std::array<double,3>&source,std::array<double,3>&out){
    if(!camera.inverseValid)return false;std::array<double,3> next{};
    for(unsigned i=0;i<3;i++){
      next[i]=camera.positiveSourceToInput[i*4+3];
      for(unsigned j=0;j<3;j++){if(!std::isfinite(source[j]))return false;next[i]+=camera.positiveSourceToInput[i*4+j]*source[j];}
      if(!std::isfinite(next[i]))return false;
    }
    out=next;return true;
}
inline bool tlToPositiveSource(const SourceCamera&camera,double x,double y,double rhw,std::array<double,3>&out){
    if(!camera.pinholeValid||!camera.inverseValid||!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(rhw)||
       rhw<1e-20||rhw>1e20||std::abs(x)>1e8||std::abs(y)>1e8)return false;
    double z=1/rhw;std::array<double,3> next={(x-camera.pinhole[2])/camera.pinhole[0]*z,(camera.pinhole[3]-y)/camera.pinhole[1]*z,z};
    for(double v:next)if(!std::isfinite(v))return false;out=next;return true;
}
}
