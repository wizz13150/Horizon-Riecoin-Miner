#include "NativeTrace.hpp"
#include <cstdlib>
#include <cstring>
#include <iostream>

// Generated original TU differs only by renaming its main. All actual miner
// operators, physical counters, guards, basis service and drains are unchanged.
int horizon_cupti_original_main(int argc,char** argv);
int main(int argc,char** argv) {
 const char* raw=std::getenv("HORIZON_NATIVE_CUPTI_RAW");
 const char* receipt=std::getenv("HORIZON_NATIVE_CUPTI_RECEIPT");
 const bool has_raw=raw&&*raw,has_receipt=receipt&&*receipt;
 // CPU-only basis/metadata modes retain the original entry and never call
 // CUPTI. On MSVC, cupti is delay-loaded only at the first function call.
 if(!has_raw&&!has_receipt)return horizon_cupti_original_main(argc,argv);
 if(has_raw!=has_receipt){std::cerr<<"Both fresh CUPTI output paths are required\n";return 84;}
 bool closed=false;
 for(int i=1;i<argc;++i)if(std::strcmp(argv[i],"--production-session-seconds")==0)closed=true;
 if(!closed){std::cerr<<"CUPTI diagnostic requires an explicit closed native lab\n";return 84;}
 if(!horizon_native_trace::begin(raw)){std::cerr<<"Native CUPTI begin rejected\n";return 84;}
 int result=80;
 try {result=horizon_cupti_original_main(argc,argv);}
 catch(const std::exception& error){std::cerr<<"Native diagnostic entry threw: "<<error.what()<<'\n';}
 catch(...){std::cerr<<"Native diagnostic entry threw an unknown exception\n";}
 // Return from the original entry has unwound its original worker resources.
 // Normal qualification still REQUIRES the inherited complete-prefix/drain
 // oracle. This wrapper adds no device fence or time-based process teardown.
 const bool trace_ok=horizon_native_trace::finish(receipt);
 std::cout<<"phase=native_cupti explicit_finish=1 original_exit="<<result
          <<" observer_mode="<<horizon_native_trace::collection_mode()
          <<" observer_completion_integrity="<<(trace_ok?1:0)
          <<" performance_promotion=0\n";
 if(result)return result;
 return trace_ok?0:84;
}
