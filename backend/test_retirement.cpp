#include "gpu_retirement.hpp"
#include <cstdio>
using namespace nfs5_live;
int main(){unsigned n=0,failed=0,destroys=0;auto check=[&](bool b){++n;failed+=!b;};
 auto attempt=[&](HRESULT q,HRESULT lost){auto r=retirement(q,lost);if(r!=Retirement::Deferred)++destroys;return r;};
 check(attempt(S_FALSE,S_OK)==Retirement::Deferred&&destroys==0);
 check(attempt(E_FAIL,S_OK)==Retirement::Deferred&&destroys==0);
 check(attempt(E_INVALIDARG,S_OK)==Retirement::Deferred&&destroys==0);
 check(attempt(S_OK,S_OK)==Retirement::Complete&&destroys==1);
 check(attempt(S_FALSE,HRESULT(0x887A0005))==Retirement::DeviceLost&&destroys==2);
 check(attempt(E_FAIL,HRESULT(0x887A0007))==Retirement::DeviceLost&&destroys==3);
 std::printf("RESULT checks=%u failed=%u deferredDestroyCalls=0\n",n,failed);return failed?1:0;
}
