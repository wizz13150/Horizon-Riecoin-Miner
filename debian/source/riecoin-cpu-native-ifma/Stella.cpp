/* (c) 2017-present Pttn and contributors (https://riecoin.xyz/rieMiner)
(c) 2018-2020 Michael Bell/Rockhawk (CPUID tools and Avx detection, assembly optimizations, improvements of work management between threads, and some more) (https://github.com/MichaelBell/) */

#include "Stella.hpp"
#include "tools.hpp"
#include "horizon_native.hpp"
#include "native_affine_roots.hpp"
#include "native_affine_prime_axis.hpp"
#include "native_affine_words.hpp"
#include "native_min5_admission.hpp"
#include "native_additional_hit_capacity.hpp"
#include "native_experimental_primorial.hpp"
#include "native_cpu_features.hpp"
#include "native_worker_placement.hpp"
#include "native_nonce_v1.hpp"
#include <future>
#include <limits>
#ifdef HORIZON_EXTERNAL_IFMA
extern "C" bool horizon_ifma_test(int,int,const uint32_t*,uint32_t*);
extern "C" bool horizon_ifma_sample(int,int,const uint32_t*,uint32_t*);
extern "C" bool horizon_ifma_admit_pinned_worker();
namespace riecoin_ifma52 { inline bool test(int w,int n,const uint32_t* a,uint32_t* b){return horizon_ifma_test(w,n,a,b);} }
#else
#include "../riecoin-bronze-r167/cpu-b231-r167-persistent-offset-grid-20260829/src/riecoin_ifma52_fermat.hpp"
#endif

namespace Stella {
// Set after immutable worker placement and before its first task admission.
static thread_local NativeCpuFeatures::Features workerCpuFeatures;
// Startup selection only: no Instance layout change or cross-TU ABI drift.
static bool nativeAffinePrimeAxisRequested() {
 static const bool enabled=[] {
  const char* value=std::getenv("HORIZON_NATIVE_AFFINE_PRIME_AXIS");
  if(!value || std::string(value)=="0")return false;
  if(std::string(value)=="1")return true;
  throw std::runtime_error("Affine prime-axis flag must be0 or1");
 }();
 return enabled;
}
static bool nativeAffineFrontierRequested() {
 static const bool enabled=[] {
  const char* value=std::getenv("HORIZON_NATIVE_AFFINE_FRONTIER");
  if(!value || std::string(value)=="0")return false;
  if(std::string(value)=="1")return true;
  throw std::runtime_error("Affine frontier flag must be0 or1");
 }();return enabled;
}
static bool nativeSharedTerminalPrefixRequested() {
 static const bool enabled=[] {
  const char* value=std::getenv("HORIZON_NATIVE_SHARED_TERMINAL_PREFIX");
  if(!value || std::string(value)=="0")return false;
  if(std::string(value)=="1")return true;
  throw std::runtime_error("Shared terminal prefix flag must be0 or1");
 }();return enabled;
}
#if defined(__x86_64__) || defined(__i586__)
#include <cpuid.h>
#define CPUID
#endif
#if defined(__linux__)
#include <sys/sysinfo.h>
#elif defined(_WIN32)
#include <sysinfoapi.h>
#endif

SysInfo::SysInfo() : _os("Unknown/Unsupported"), _cpuArchitecture("Unknown"), _cpuBrand("Unknown"), _physicalMemory(0ULL), _avx(false), _avx2(false), _avx512(false) {
#if defined(__linux__)
	_os = "Linux";
	struct sysinfo si;
	if (sysinfo(&si) == 0)
		_physicalMemory = si.totalram;
#elif defined(_WIN32)
	_os = "Windows";
	MEMORYSTATUSEX statex;
	statex.dwLength = sizeof(statex);
	if (GlobalMemoryStatusEx(&statex) != 0)
		_physicalMemory = statex.ullTotalPhys;
#endif
#if defined(__x86_64__)
	_cpuArchitecture = "x64";
	_cpuBrand = "Unknown x64 CPU";
#elif defined(__i386__)
	_cpuArchitecture = "x86";
	_cpuBrand = "Unknown x86 CPU";
#elif defined(__aarch64__)
	_cpuArchitecture = "Arm64";
	_cpuBrand = "Unknown Arm64 CPU";
#elif defined(__arm__)
	_cpuArchitecture = "Arm";
	_cpuBrand = "Unknown Arm32 CPU";
#endif
#if defined(CPUID)
	if (__get_cpuid_max(0x80000004, nullptr)) {
		uint32_t brand[64];
		__get_cpuid(0x80000002, brand    , brand + 1, brand +  2, brand + 3);
		__get_cpuid(0x80000003, brand + 4, brand + 5, brand +  6, brand + 7);
		__get_cpuid(0x80000004, brand + 8, brand + 9, brand + 10, brand + 11);
		_cpuBrand = reinterpret_cast<char*>(brand);
	}
	
	const auto usable=NativeCpuFeatures::usable();
	_avx=usable.avx;_avx2=usable.avx2;_avx512=usable.avx512;
#endif
}

std::vector<uint64_t> generatePrimeTable(const uint64_t limit) {
	if (limit < 2) return {};
	std::vector<uint64_t> compositeTable(limit/128ULL + 1ULL, 0ULL); // Booleans indicating whether an odd number is composite: 0000100100101100...
	for (uint64_t f(3ULL) ; f*f <= limit ; f += 2ULL) { // Eliminate f and its multiples m for odd f from 3 to square root of the limit
		if (compositeTable[f >> 7ULL] & (1ULL << ((f >> 1ULL) & 63ULL))) continue; // Skip if f is composite (f and its multiples were already eliminated)
		for (uint64_t m((f*f) >> 1ULL) ; m <= (limit >> 1ULL) ; m += f) // Start eliminating at f^2 (multiples of f below were already eliminated)
			compositeTable[m >> 6ULL] |= 1ULL << (m & 63ULL);
	}
	std::vector<uint64_t> primeTable(1, 2);
	for (uint64_t i(1ULL) ; (i << 1ULL) + 1ULL <= limit ; i++) { // Fill the prime table using the composite table
		if (!(compositeTable[i >> 6ULL] & (1ULL << (i & 63ULL))))
			primeTable.push_back((i << 1ULL) + 1ULL); // Add prime number 2i + 1
	}
	return primeTable;
}

#ifdef __SSE2__
#include "external/gmp_util.h"
extern "C" {
	void rie_mod_1s_4p_cps(uint64_t *cps, uint64_t p);
	mp_limb_t rie_mod_1s_4p(mp_srcptr ap, mp_size_t n, uint64_t ps, uint64_t cnt, uint64_t* cps);
	mp_limb_t rie_mod_1s_2p_4times(mp_srcptr ap, mp_size_t n, uint32_t* ps, uint32_t cnt, uint64_t* cps, uint64_t* remainders);
#ifdef __AVX2__
	mp_limb_t rie_mod_1s_2p_8times(mp_srcptr ap, mp_size_t n, uint32_t* ps, uint32_t cnt, uint64_t* cps, uint64_t* remainders);
#endif
}
#else
uint64_t mulMod(const uint64_t a, const uint64_t b, const uint64_t c) { // (ab) % c without assembly optimizations
#ifdef __SIZEOF_INT128__
	return (static_cast<__uint128_t>(a)*b) % c;
#else
	mpz_class tmp;
	mpz_set_ui(tmp.get_mpz_t(), a);
	mpz_mul_ui(tmp.get_mpz_t(), tmp.get_mpz_t(), b);
	return mpz_tdiv_ui(tmp.get_mpz_t(), c);
#endif
}
#endif

constexpr uint64_t nPrimesTo2p32(203280221);
constexpr int factorsCacheSize(16384);
constexpr uint16_t maxSieveWorkers(64); // There is a noticeable performance penalty using Std Vector or Arrays so we are using Raw Arrays.
thread_local uint64_t** factorsCache{nullptr};
thread_local uint64_t** factorsCacheCounts{nullptr};
thread_local uint16_t threadId(65535);

#include "native_root_progression.hpp"
void Instance::init(const Configuration &configuration) {
	// The initializing thread cannot certify the other selected packages.
	// Worker-local admission is completed at the placement gate in startThreads.
	HorizonNative::ifmaAvailable.store(false);
	HorizonNative::ifmaChecked.store(false);
	_initMessages = {};
	if (_inited) {
		_initMessages.push_back("The miner is already initialized\n"s);
		return;
	}
	
	_threads = configuration.threads;
	if (_threads == 0) {
		_threads = std::thread::hardware_concurrency();
		if (_threads == 0) {
			_initMessages.push_back("Could not detect number of Threads, setting to 1.\n"s);
			_threads = 1;
		}
	}
	
	_pattern = configuration.pattern;
	std::transform(_pattern.begin(), _pattern.end(), std::back_inserter(_halfPattern), [](uint64_t n) {return n >> 1;});
	_patternMin = configuration.patternMin;
	_primeCountTarget = configuration.primeCountTarget;
	_primeCountMin = configuration.primeCountMin;
	_primorialOffsetsU64 = configuration.primorialOffsets;
	if (_primorialOffsetsU64.size() == 0) { // Set the default Primorial Offsets if not chosen (must be chosen if the chosen pattern is not hardcoded)
		auto defaultPrimorialOffsetsIterator(std::find_if(defaultConstellationData.begin(), defaultConstellationData.end(), [this](const auto& constellationData) {return constellationData.first == _pattern;}));
		if (defaultPrimorialOffsetsIterator == defaultConstellationData.end()) {
			_initMessages.push_back("No hardcoded Constellation Offsets chosen and no Primorial Offset set.\n"s);
			return;
		}
		_primorialOffsetsU64 = defaultPrimorialOffsetsIterator->second;
		// Optimized Primorial Offsets if available.
		if (configuration.initialBits < 2180 && (_pattern == std::vector<uint64_t>{0, 2, 4, 2, 4, 6, 2} || _pattern == std::vector<uint64_t>{0, 2, 4, 2, 4, 6, 2, 6} || _pattern == std::vector<uint64_t>{0, 2, 4, 2, 4, 6, 2, 6, 4} || _pattern == std::vector<uint64_t>{0, 2, 4, 2, 4, 6, 2, 6, 4, 2}))
			_primorialOffsetsU64 = {114023297140211ULL, 114189340938131ULL, 114355384736051ULL, 114521428533971ULL, 145799289681161ULL, 145844141558231ULL, 145888993435301ULL, 145933845312371ULL, 220452326319761ULL, 220469307413891ULL, 220486288508021ULL, 220503269602151ULL, 235290683530361ULL, 235367427477641ULL, 235444171424921ULL, 235520915372201ULL, 294911989246991ULL, 295129811972111ULL, 295347634697231ULL, 295565457422351ULL, 345279548696891ULL, 345390797864921ULL, 345502047032951ULL, 345613296200981ULL, 353247262660751ULL, 353395658218061ULL, 353544053775371ULL, 353692449332681ULL, 393391977659951ULL, 393554263173341ULL, 393716548686731ULL, 393878834200121ULL, 437171043550511ULL, 437359375794611ULL, 437547708038711ULL, 437736040282811ULL, 547374026909441ULL, 547566452933231ULL, 547758878957021ULL, 547951304980811ULL, 624475220164331ULL, 624728375797061ULL, 624981531429791ULL, 625234687062521ULL, 727343907387941ULL, 727564067888501ULL, 727784228389061ULL, 728004388889621ULL, 770217042177041ULL, 770410293094901ULL, 770603544012761ULL, 770796794930621ULL, 942173182708601ULL, 942393875821241ULL, 942614568933881ULL, 942835262046521ULL, 987033700014821ULL, 987192352739051ULL, 987351005463281ULL, 987509658187511ULL, 992287041033131ULL, 992305282156031ULL, 992323523278931ULL, 992341764401831ULL, 1196266900300931ULL, 1196331655791731ULL, 1196396411282531ULL, 1196461166773331ULL, 1363806213708551ULL, 1363923696714191ULL, 1364041179719831ULL, 1364158662725471ULL, 1504145477032811ULL, 1504390303845041ULL, 1504635130657271ULL, 1504879957469501ULL, 1506606424567241ULL, 1506633383579321ULL, 1506660342591401ULL, 1506687301603481ULL, 1547277513006761ULL, 1547538621604511ULL, 1547799730202261ULL, 1548060838800011ULL, 1551543396451661ULL, 1551708809259221ULL, 1551874222066781ULL, 1552039634874341ULL, 1554535163864141ULL, 1554630942026621ULL, 1554726720189101ULL, 1554822498351581ULL};
		else if (configuration.initialBits < 2180 && _pattern == std::vector<uint64_t>{0, 2, 6, 4, 2, 4, 2})
			_primorialOffsetsU64 = {226193845148639ULL, 226374233346629ULL, 226554621544619ULL, 226735009742609ULL, 301570107719129ULL, 301713410008259ULL, 301856712297389ULL, 302000014586519ULL, 443216221842839ULL, 443355092154419ULL, 443493962465999ULL, 443632832777579ULL, 594353915119409ULL, 594554524107989ULL, 594755133096569ULL, 594955742085149ULL, 602484187049189ULL, 602527797215789ULL, 602571407382389ULL, 602615017548989ULL, 620850037212269ULL, 621267059407859ULL, 621684081603449ULL, 622101103799039ULL, 631774346860829ULL, 632202123099719ULL, 632629899338609ULL, 633057675577499ULL, 638409170551289ULL, 638417212765469ULL, 638425254979649ULL, 638433297193829ULL, 652691407502999ULL, 652768901389469ULL, 652846395275939ULL, 652923889162409ULL, 715627356082349ULL, 715866860827829ULL, 716106365573309ULL, 716345870318789ULL, 751355932060829ULL, 751594040050949ULL, 751832148041069ULL, 752070256031189ULL, 847107141137429ULL, 847125608236079ULL, 847144075334729ULL, 847162542433379ULL, 850067287283309ULL, 850306665932819ULL, 850546044582329ULL, 850785423231839ULL, 963140918896139ULL, 963391264321469ULL, 963641609746799ULL, 963891955172129ULL, 1322395947238349ULL, 1322624640823469ULL, 1322853334408589ULL, 1323082027993709ULL, 1426366146255299ULL, 1426606782441089ULL, 1426847418626879ULL, 1427088054812669ULL, 1450867151696099ULL, 1450935595771799ULL, 1451004039847499ULL, 1451072483923199ULL};
		else if (configuration.initialBits < 2180 && _pattern == std::vector<uint64_t>{0, 6, 2, 6, 4, 2, 4, 2})
			_primorialOffsetsU64 = {226193845148633ULL, 226374233346623ULL, 226554621544613ULL, 226735009742603ULL, 301570107719123ULL, 301713410008253ULL, 301856712297383ULL, 302000014586513ULL, 443216221842833ULL, 443355092154413ULL, 443493962465993ULL, 443632832777573ULL, 594353915119403ULL, 594554524107983ULL, 594755133096563ULL, 594955742085143ULL, 602484187049183ULL, 602527797215783ULL, 602571407382383ULL, 602615017548983ULL, 620850037212263ULL, 621267059407853ULL, 621684081603443ULL, 622101103799033ULL, 631774346860823ULL, 632202123099713ULL, 632629899338603ULL, 633057675577493ULL, 638409170551283ULL, 638417212765463ULL, 638425254979643ULL, 638433297193823ULL, 652691407502993ULL, 652768901389463ULL, 652846395275933ULL, 652923889162403ULL, 715627356082343ULL, 715866860827823ULL, 716106365573303ULL, 716345870318783ULL, 751355932060823ULL, 751594040050943ULL, 751832148041063ULL, 752070256031183ULL, 847107141137423ULL, 847125608236073ULL, 847144075334723ULL, 847162542433373ULL, 850067287283303ULL, 850306665932813ULL, 850546044582323ULL, 850785423231833ULL, 963140918896133ULL, 963391264321463ULL, 963641609746793ULL, 963891955172123ULL, 1322395947238343ULL, 1322624640823463ULL, 1322853334408583ULL, 1323082027993703ULL, 1426366146255293ULL, 1426606782441083ULL, 1426847418626873ULL, 1427088054812663ULL, 1450867151696093ULL, 1450935595771793ULL, 1451004039847493ULL, 1451072483923193ULL};
		else if (configuration.initialBits < 2180 && _pattern == std::vector<uint64_t>{0, 4, 6, 2, 6, 4, 2, 4, 2})
			_primorialOffsetsU64 = {226193845148629ULL, 226374233346619ULL, 226554621544609ULL, 226735009742599ULL, 301570107719119ULL, 301713410008249ULL, 301856712297379ULL, 302000014586509ULL, 443216221842829ULL, 443355092154409ULL, 443493962465989ULL, 443632832777569ULL, 594353915119399ULL, 594554524107979ULL, 594755133096559ULL, 594955742085139ULL, 602484187049179ULL, 602527797215779ULL, 602571407382379ULL, 602615017548979ULL, 620850037212259ULL, 621267059407849ULL, 621684081603439ULL, 622101103799029ULL, 631774346860819ULL, 632202123099709ULL, 632629899338599ULL, 633057675577489ULL, 638409170551279ULL, 638417212765459ULL, 638425254979639ULL, 638433297193819ULL, 652691407502989ULL, 652768901389459ULL, 652846395275929ULL, 652923889162399ULL, 715627356082339ULL, 715866860827819ULL, 716106365573299ULL, 716345870318779ULL, 751355932060819ULL, 751594040050939ULL, 751832148041059ULL, 752070256031179ULL, 847107141137419ULL, 847125608236069ULL, 847144075334719ULL, 847162542433369ULL, 850067287283299ULL, 850306665932809ULL, 850546044582319ULL, 850785423231829ULL, 963140918896129ULL, 963391264321459ULL, 963641609746789ULL, 963891955172119ULL, 1322395947238339ULL, 1322624640823459ULL, 1322853334408579ULL, 1323082027993699ULL, 1426366146255289ULL, 1426606782441079ULL, 1426847418626869ULL, 1427088054812659ULL, 1450867151696089ULL, 1450935595771789ULL, 1451004039847489ULL, 1451072483923189ULL};
		else if (configuration.initialBits < 2180 && _pattern == std::vector<uint64_t>{0, 2, 4, 6, 2, 6, 4, 2, 4, 2})
			_primorialOffsetsU64 = {226193845148627ULL, 226374233346617ULL, 226554621544607ULL, 226735009742597ULL, 301570107719117ULL, 301713410008247ULL, 301856712297377ULL, 302000014586507ULL, 443216221842827ULL, 443355092154407ULL, 443493962465987ULL, 443632832777567ULL, 594353915119397ULL, 594554524107977ULL, 594755133096557ULL, 594955742085137ULL, 602484187049177ULL, 602527797215777ULL, 602571407382377ULL, 602615017548977ULL, 620850037212257ULL, 621267059407847ULL, 621684081603437ULL, 622101103799027ULL, 631774346860817ULL, 632202123099707ULL, 632629899338597ULL, 633057675577487ULL, 638409170551277ULL, 638417212765457ULL, 638425254979637ULL, 638433297193817ULL, 652691407502987ULL, 652768901389457ULL, 652846395275927ULL, 652923889162397ULL, 715627356082337ULL, 715866860827817ULL, 716106365573297ULL, 716345870318777ULL, 751355932060817ULL, 751594040050937ULL, 751832148041057ULL, 752070256031177ULL, 847107141137417ULL, 847125608236067ULL, 847144075334717ULL, 847162542433367ULL, 850067287283297ULL, 850306665932807ULL, 850546044582317ULL, 850785423231827ULL, 963140918896127ULL, 963391264321457ULL, 963641609746787ULL, 963891955172117ULL, 1322395947238337ULL, 1322624640823457ULL, 1322853334408577ULL, 1323082027993697ULL, 1426366146255287ULL, 1426606782441077ULL, 1426847418626867ULL, 1427088054812657ULL, 1450867151696087ULL, 1450935595771787ULL, 1451004039847487ULL, 1451072483923187ULL};
	}
	_primorialOffsets = v64ToVMpz(_primorialOffsetsU64);
	
	const auto initialBits(configuration.initialBits);
	_sieveWorkers = configuration.sieveWorkers;
	const double primorialLog2Approx(static_cast<double>(configuration.initialTargetBits) - 40.);
	if (_sieveWorkers == 0) {
		double proportion(0.);
		if (_pattern.size() >= 10) proportion = std::exp(-0.00053*primorialLog2Approx);
		else if (_pattern.size() == 9) proportion = std::exp(-0.00065*primorialLog2Approx);
		else if (_pattern.size() == 8) proportion = std::exp(-0.00088*primorialLog2Approx);
		else if (_pattern.size() == 7) proportion = std::exp(-0.0013*primorialLog2Approx);
		else if (_pattern.size() == 6) proportion = std::exp(-0.0021*primorialLog2Approx);
		else if (_pattern.size() == 5) proportion = std::exp(-0.0037*primorialLog2Approx);
		else if (_pattern.size() == 4) proportion = std::exp(-0.0059*primorialLog2Approx);
		if (proportion > 1.) proportion = 1.;
		_sieveWorkers = std::ceil(proportion*static_cast<double>(_threads));
	}
	_sieveWorkers = std::min(static_cast<int>(_sieveWorkers), static_cast<int>(_threads) - 1);
	_sieveWorkers = std::max(static_cast<int>(_sieveWorkers), 1);
	_sieveWorkers = std::min(_sieveWorkers, maxSieveWorkers);
	_sieveWorkers = std::min(static_cast<int>(_sieveWorkers), static_cast<int>(_primorialOffsets.size()));
	
	_primeTableLimit = configuration.primeTableLimit;
	if (_primeTableLimit == 0) {
		uint64_t primeTableLimitMax(4294967296ULL);
		if (sysInfo.getPhysicalMemory() == 0ULL) // Could not detect Ram, reasonable default for a machine with 4 GiB.
			primeTableLimitMax = 1073741824ULL;
		else if (sysInfo.getPhysicalMemory() < 536870912ULL) // A Vintage Computer, maybe...
			primeTableLimitMax = 67108864ULL;
		else if (sysInfo.getPhysicalMemory() < 34359738368ULL)
			primeTableLimitMax = sysInfo.getPhysicalMemory()/8ULL;
		_primeTableLimit = std::pow(initialBits, 6.)/std::pow(2., 3.*static_cast<double>(_pattern.size()) + 7.);
		if (_threads > 32) {
			_primeTableLimit *= 32;
			_primeTableLimit /= static_cast<double>(_threads);
		}
		_primeTableLimit = std::min(_primeTableLimit, primeTableLimitMax);
	}
	
	_optionalPrimeLimit=0;
	if(const char* value=std::getenv("HORIZON_NATIVE_OPTIONAL_PRIME_LIMIT")) {
		std::size_t end=0;
		const uint64_t limit=std::stoull(value,&end);
		if(end!=std::strlen(value) || (limit && (limit<100000 || limit>_primeTableLimit)))
			throw std::runtime_error("Invalid optional-member sieve limit");
		if(limit && (_patternMin.size()<2 || !_patternMin[0] || !_patternMin[1]))
			throw std::runtime_error("Deep two-member admission requires both members mandatory");
		_optionalPrimeLimit=limit;
	}
	std::vector<uint64_t> primes;
	uint64_t primeTableFileBytes, savedPrimes(0), largestSavedPrime;
	std::fstream file(primeTableFile);
	if (file) {
		file.seekg(0, std::ios::end);
		primeTableFileBytes = file.tellg();
		savedPrimes = primeTableFileBytes/sizeof(decltype(primes)::value_type);
		if (savedPrimes > 0) {
			file.seekg(-static_cast<int64_t>(sizeof(decltype(primes)::value_type)), std::ios::end);
			file.read(reinterpret_cast<char*>(&largestSavedPrime), sizeof(decltype(primes)::value_type));
		}
	}
	std::chrono::time_point<std::chrono::steady_clock> t0(std::chrono::steady_clock::now());
	_primeTableExtracted = false;
	if (savedPrimes > 0 && _primeTableLimit >= 1048576 && _primeTableLimit <= largestSavedPrime) {
		uint64_t nPrimesUpperBound(std::min(1.085*static_cast<double>(_primeTableLimit)/std::log(static_cast<double>(_primeTableLimit)), static_cast<double>(savedPrimes))); // 1.085 = max(π(p)log(p)/p) for p >= 2^20
		try {
			primes = std::vector<uint64_t>(nPrimesUpperBound);
		}
		catch (std::bad_alloc& ba) {
			_initMessages.push_back("Unable to allocate memory for the prime table. Try to reduce the PrimeTableLimit parameter.\n"s);
			return;
		}
		file.seekg(0, std::ios::beg);
		file.read(reinterpret_cast<char*>(primes.data()), nPrimesUpperBound*sizeof(decltype(primes)::value_type));
		file.close();
		for (auto i(primes.size() - 1) ; i > 0 ; i--) {
			if (primes[i] <= _primeTableLimit) {
				primes.resize(i + 1);
				break;
			}
		}
		_primeTableExtracted = true;
		_primeTableGenerationTime = timeSince(t0);
	}
	else {
		try {
			primes = generatePrimeTable(_primeTableLimit);
		}
		catch (std::bad_alloc& ba) {
			_initMessages.push_back("Unable to allocate memory for the prime table. Try to reduce the PrimeTableLimit parameter.\n"s);
			return;
		}
		_primeTableGenerationTime = timeSince(t0);
	}

	if (primes.size() % 2 == 1) // Needs to be even to use SIMD sieving optimizations
		primes.pop_back();
	
	try {
		_primes32.reserve(std::min(static_cast<decltype(_primes32)::value_type>(nPrimesTo2p32), static_cast<decltype(_primes32)::value_type>(primes.size())));
		if (primes.size() > nPrimesTo2p32) _primes64.reserve(primes.size() - nPrimesTo2p32);
	}
	catch (std::bad_alloc& ba) {
		_initMessages.push_back("Unable to allocate memory for the prime table. Try to reduce the PrimeTableLimit parameter.\n"s);
		return;
	}

	for (size_t i = 0; i < primes.size(); ++i) {
		if (primes[i] < (1ULL << 32)) _primes32.push_back(primes[i]);
		else _primes64.push_back(primes[i]);
	}
	
	_nPrimes = primes.size();
	_nPrimes32 = _primes32.size();
	primes.clear();

	_sieveBits = configuration.sieveBits;
	if (_sieveBits == 0) {
		if (sysInfo.getCpuArchitecture() == "x64")
			_sieveBits = _sieveWorkers <= 4 ? 25 : 24;
		else
			_sieveBits = _sieveWorkers <= 4 ? 23 : 22;
	}
	_sieveSize = 1 << _sieveBits;
	_sieveWords = _sieveSize/64;
	_sieveIterations = configuration.sieveIterations;
	if (_sieveIterations == 0)
		_sieveIterations = 16;
	_factorMax = _sieveIterations*_sieveSize;
	_compactSegments=false;
	if(const auto* v=std::getenv("HORIZON_NATIVE_COMPACT_SEGMENTS"))_compactSegments=std::string(v)=="1";
	if(_compactSegments && _factorMax>(1ULL<<32))throw std::runtime_error("Compact absolute factors exceed uint32 ABI");
	
	// The primorial times the maximum factor should be smaller than the allowed limit for the target offset.
	mpz_class primorialLimit(1);
	primorialLimit <<= configuration.initialTargetBits;
	primorialLimit--;
	primorialLimit /= u64ToMpz(_factorMax);
	if (primorialLimit == 0) {
		_initMessages.push_back("The Difficulty is too low. Try to increase it or decrease the Sieve Size/Iterations.\n"s);
		return;
	}
	mpz_set_ui(_primorial.get_mpz_t(), 1);
	for (uint64_t i(0) ; i < _primes32.size() ; i++) {
		if (_primorial*_primes32[i] >= primorialLimit) {
			_primorialNumber = i;
			break;
		}
		_primorial *= _primes32[i];
		if (i + 1 == _primes32.size())
			_primorialNumber = i + 1;
	}
	_primorialOffsetDiff.resize(_sieveWorkers - 1);
	if(const auto* requested=std::getenv("HORIZON_NATIVE_PRIMORIAL_NUMBER")) {
		const auto number=std::stoul(requested);
		if(number) {
			if(number>_primorialNumber || number<2)throw std::runtime_error("Pinned primorial exceeds the exact proof-factor window");
			_primorial=1;
			for(unsigned i=0;i<number;++i)_primorial*=_primes32[i];
			_primorialNumber=number;
		}
	}
	_experimentalPrimorial32=false;
	if(const auto* value=std::getenv("HORIZON_NATIVE_EXPERIMENTAL_PRIMORIAL")){
		const std::string requested(value);
		if(!requested.empty()&&requested!="0"&&requested!="32")throw std::runtime_error("Experimental primorial profile supports only0 or32");
		_experimentalPrimorial32=requested=="32";
	}
	if(_experimentalPrimorial32){
		_primorial=NativeExperimentalPrimorial::p32(_primes32);
		_primorialNumber=32;
		_experimentalOffsetWindowBits=configuration.initialTargetBits;
	}
	_patternCumulative = std::vector<uint64_t>(_pattern.size(), 0);
	std::partial_sum(_pattern.begin(), _pattern.end(), _patternCumulative.begin(), std::plus<uint64_t>());
	const uint64_t constellationDiameter(_patternCumulative.back());
	if(_experimentalPrimorial32){
		NativeExperimentalPrimorial::configuration(_primorial,_factorMax,_primorialOffsetsU64,constellationDiameter,_experimentalOffsetWindowBits);
		_initMessages.push_back("Experimental primorial32 enabled; exact nonce and bounded local factors retained, no performance or coverage claim.\n"s);
	}
	for (int j(1) ; j < _sieveWorkers ; j++)
		_primorialOffsetDiff[j - 1] = _primorialOffsetsU64[j] - _primorialOffsetsU64[j - 1] - constellationDiameter;
	
	// Precomputing data used to speed up presieving computations.
	t0 = std::chrono::steady_clock::now();
#ifdef __SSE2__
	const uint64_t precompPrimes(std::min(_nPrimes, 5586502348UL)); // Precomputation only works up to p = 2^37
#endif
	try {
		_modularInverses32.resize(_primes32.size());
		_modularInverses64.resize(_primes64.size()); // Table of inverses of the primorial modulo a prime number in the table with index >= primorialNumber.
#ifdef __SSE2__
		_modPrecompute.resize(precompPrimes);
#endif
	}
	catch (std::bad_alloc& ba) {
		_initMessages.push_back("Unable to allocate memory for the precomputed data. Try to reduce the PrimeTableLimit parameter.\n"s);
		return;
	}
	const uint64_t blockSize((_nPrimes - _primorialNumber + _threads - 1)/_threads);
	std::thread threads[_threads];
	for (uint16_t j(0) ; j < _threads ; j++) {
		threads[j] = std::thread([&, j]() {
			mpz_class modularInverse, prime;
			const uint64_t endIndex(std::min(_primorialNumber + (j + 1)*blockSize, _nPrimes));
			for (uint64_t i(_primorialNumber + j*blockSize) ; i < endIndex ; i++) {
				uint64_t p(_getPrime(i));
				mpz_set_ui(prime.get_mpz_t(), p);
				mpz_invert(modularInverse.get_mpz_t(), _primorial.get_mpz_t(), prime.get_mpz_t()); // modularInverse*primorial ≡ 1 (mod prime)
				if (i < nPrimesTo2p32) _modularInverses32[i] = static_cast<uint32_t>(mpz_get_ui(modularInverse.get_mpz_t()));
				else _modularInverses64[i - nPrimesTo2p32] = mpz_get_ui(modularInverse.get_mpz_t());
#ifdef __SSE2__
				if (i < precompPrimes)
					rie_mod_1s_4p_cps(&_modPrecompute[i], p);
#endif
			}
		});
	}
	for (uint16_t j(0) ; j < _threads ; j++)
		threads[j].join();
	_modularInversesGenerationTime = timeSince(t0);
	
	uint64_t additionalFactorsCountEstimation(0); // tupleSize*factorMax*(sum of 1/p, for p in the prime table >= factorMax); it is the estimation of how many such p will eliminate a factor (factorMax/p being the probability of the modulo p being < factorMax)
	double sumInversesOfPrimes(0.);
	_primesIndexThreshold = 0; // Number of prime numbers smaller than factorMax in the table
	for (uint64_t i(0) ; i < _nPrimes ; i++) {
		const uint64_t p(_getPrime(i));
		if (p >= _factorMax || (_optionalPrimeLimit && p>_optionalPrimeLimit)) {
			if (_primesIndexThreshold == 0) {
				_primesIndexThreshold = i;
				if (_primesIndexThreshold % 2 == 1) // Needs to be even to use SIMD sieving optimizations
					_primesIndexThreshold--;
			}
		}
	}
	if (_primesIndexThreshold == 0)
		_primesIndexThreshold = _nPrimes;
	for(uint64_t i=_primesIndexThreshold;i<_nPrimes;++i) {
		const auto p=_getPrime(i);
		const auto members=(_optionalPrimeLimit && p>_optionalPrimeLimit)?2U:_pattern.size();
		sumInversesOfPrimes+=static_cast<double>(members)/static_cast<double>(p);
	}
	_sparsePrimeIndex=_primesIndexThreshold;
	if(const char* setting=std::getenv("HORIZON_NATIVE_SLAB_BUCKETS"))_slabBuckets=std::string(setting)=="1";
	if(const char* setting=std::getenv("HORIZON_NATIVE_BUCKET_MULT")){
		const unsigned long multiplier=std::strtoul(setting,nullptr,10);
		if(multiplier>=1 && multiplier<=16 && _pattern.size()*_primesIndexThreshold<=UINT32_MAX){
			const uint64_t threshold=std::min(_factorMax,_sieveSize*multiplier);
			for(uint64_t i=_primorialNumber;i<_primesIndexThreshold;++i)if(_getPrime(i)>=threshold){_sparsePrimeIndex=i&~uint64_t(1);break;}
		}
	}
	_parallelSieveParts=0;
	_assistSieve=false;
	if(const char* setting=std::getenv("HORIZON_NATIVE_ASSIST_SIEVE")) {
		if(std::string(setting)!="0" && std::string(setting)!="1")
			throw std::runtime_error("Sieve assistance flag must be0 or1");
		_assistSieve=std::string(setting)=="1";
	}
	_assistQuantumUs=0;
	_assistFusedQueue=false;
	if(const char* setting=std::getenv("HORIZON_NATIVE_ASSIST_FUSED_QUEUE")) {
		const std::string text(setting);
		if(text!="0" && text!="1")throw std::runtime_error("Fused assistance queue flag must be0 or1");
		_assistFusedQueue=text=="1";
		if(_assistFusedQueue && !_assistSieve)throw std::runtime_error("Fused queue requires qualified sieve assistance");
	}
	if(const char* setting=std::getenv("HORIZON_NATIVE_ASSIST_QUANTUM_US")) {
		const std::string text(setting);
		if(text.empty() || text.find_first_not_of("0123456789")!=std::string::npos)
			throw std::runtime_error("Assist quantum must be0 or250..100000 microseconds");
		const auto value=std::stoull(text);
		if(value && (!_assistSieve || value<250 || value>100000))
			throw std::runtime_error("Assist quantum requires assistance and250..100000 microseconds");
		_assistQuantumUs=static_cast<unsigned>(value);
	}
	if(const char* setting=std::getenv("HORIZON_NATIVE_PARALLEL_SIEVE")) {
		if(std::string(setting)=="1" && _threads>1) _parallelSieveParts=std::min<unsigned>(_threads,4);
	}
	const bool spatialSieve=std::getenv("HORIZON_NATIVE_SPATIAL_SIEVE") && std::string(std::getenv("HORIZON_NATIVE_SPATIAL_SIEVE"))=="1";
	if(_assistSieve) {
		if(_parallelSieveParts || spatialSieve || _threads<2 || _sieveWorkers!=1)
			throw std::runtime_error("Sieve assistance requires2+threads, one sieve and no parallel/spatial composition");
		_parallelSieveParts=std::min<unsigned>(_threads,4);
	}
	_parallelSieveBounds.clear();
	if(_parallelSieveParts) {
		if(_sparsePrimeIndex!=_primesIndexThreshold)throw std::runtime_error("Parallel dense sieve requires bucket mode off");
		if(spatialSieve) {
			if(_compactSegments)throw std::runtime_error("Spatial owner pipelines require independent candidate tasks");
			if(_primesIndexThreshold>_nPrimes32)throw std::runtime_error("Spatial sieve requires uint32 primes");
			if(_sieveWords%_parallelSieveParts)throw std::runtime_error("Spatial sieve requires word-aligned equal ownership");
			// Packed modulo step per prime, shared immutable by every spatial
			// owner. No division in the steady-state segment traversal.
			_parallelSieveBounds.assign((_primesIndexThreshold+1)/2,0);
			for(uint64_t i=_primorialNumber;i<_primesIndexThreshold;++i) {
				const uint64_t p=_getPrime(i),step=p>_sieveSize?_sieveSize:_sieveSize%p;
				_parallelSieveBounds[i/2]|=step<<((i&1)*32);
			}
		} else {
		// Partition by expected marks AND root scans, not by prime count: the
		// small-prime prefix otherwise monopolizes one worker. Interior bounds
		// are even because the existing SIMD kernels consume pairs of primes.
		long double total=0;
		uint64_t tailBegin=_primorialNumber;
		if(nativeSharedTerminalPrefixRequested()) {
			for(;tailBegin<_primesIndexThreshold && _getPrime(tailBegin)<=1000000;++tailBegin){}
			if(tailBegin==_primorialNumber || tailBegin==_primesIndexThreshold)
				throw std::runtime_error("Shared prefix requires nonempty prefix<=1M and tail");
		}
		for(uint64_t i=tailBegin;i<_primesIndexThreshold;++i)total+=1.L+static_cast<long double>(_sieveSize)/_getPrime(i);
		_parallelSieveBounds.push_back(tailBegin);
		long double cumulative=0;
		for(uint64_t i=tailBegin;i<_primesIndexThreshold;++i) {
			cumulative+=1.L+static_cast<long double>(_sieveSize)/_getPrime(i);
			if(((i+1)&1)==0 && _parallelSieveBounds.size()<_parallelSieveParts &&
			   cumulative>=total*_parallelSieveBounds.size()/_parallelSieveParts)
				_parallelSieveBounds.push_back(i+1);
		}
		while(_parallelSieveBounds.size()<_parallelSieveParts)_parallelSieveBounds.push_back(_primesIndexThreshold);
		_parallelSieveBounds.push_back(_primesIndexThreshold);
		}
	}
	_affineRoots=false;
	if(const char* setting=std::getenv("HORIZON_NATIVE_AFFINE_ROOTS"))_affineRoots=std::string(setting)=="1";
	if(_affineRoots && (_patternCumulative!=std::vector<uint64_t>{0,2,6,8,12,18,20} ||
	   _sparsePrimeIndex!=_primesIndexThreshold || (_parallelSieveParts && !_assistSieve) ||
	   _primesIndexThreshold>_nPrimes32))
		throw std::runtime_error("Affine root experiment requires the supported seven-member dense uint32 layout");
	_affineWordPrimeLimit=nativeAffineWordPrimeLimit(std::getenv("HORIZON_NATIVE_AFFINE_WORD_LIMIT"),_affineRoots);
	_periodicWordPrimeLimit=nativeAffineWordPrimeLimit(std::getenv("HORIZON_NATIVE_PERIODIC_WORD_LIMIT"),_affineRoots);
	if(_periodicWordPrimeLimit>1024 || (_periodicWordPrimeLimit && _affineWordPrimeLimit))
		throw std::runtime_error("Periodic words require a separately qualified limit0..1024 profile");
	_min5Admission=false;
	if(const char* setting=std::getenv("HORIZON_NATIVE_MIN5_ADMISSION")){
		if(std::string(setting)!="0" && std::string(setting)!="1")
			throw std::runtime_error("Min5 admission flag must be0 or1");
		_min5Admission=std::string(setting)=="1";
	}
	const char* saturation=std::getenv("HORIZON_NATIVE_SATURATION_PROBE");
	if(nativeAffineFrontierRequested() && (!_affineRoots || _min5Admission || _affineWordPrimeLimit ||
	   _sieveSize>=affine_prime_axis_v1::signed_domain_limit))
		throw std::runtime_error("Frontier requires qualified affine strict-seven dense32 layout");
	if(nativeSharedTerminalPrefixRequested() && (!nativeAffineFrontierRequested() || !_assistSieve || spatialSieve ||
	   _sieveSize>(1ULL<<25) || !_sieveWords || (_sieveSize&63) || _min5Admission || _affineWordPrimeLimit))
		throw std::runtime_error("Shared terminal prefix requires frontier/assistance/strict7, word-aligned S<=2^25");
	if(nativeAffinePrimeAxisRequested() && !nativeAffineFrontierRequested() && (!_affineRoots || _min5Admission ||
	   _periodicWordPrimeLimit || _affineWordPrimeLimit ||
	   _sieveSize>UINT32_MAX))
		throw std::runtime_error("Prime-axis requires supported strict-seven dense prefix without word/min5 composition");
	if(_assistSieve && (!_affineRoots || _min5Admission || (_periodicWordPrimeLimit && !nativeSharedTerminalPrefixRequested()) ||
	   _affineWordPrimeLimit || _primeCountTarget!=7 || (_primeCountMin!=5 && _primeCountMin!=7) || _sieveSize>UINT32_MAX))
		throw std::runtime_error("Sieve assistance requires affine strict-seven dense32 admission with target7/minimum5or7; got target="+
			std::to_string(_primeCountTarget)+" minimum="+std::to_string(_primeCountMin));
	if(_min5Admission && (!_affineRoots || _patternCumulative!=std::vector<uint64_t>{0,2,6,8,12,18,20} ||
	   _patternMin!=std::vector<bool>{true,true,false,false,false,false,false} ||
	   _primeCountTarget!=7 || _primeCountMin!=5 || _sieveSize<64 || (_sieveSize&63) || _sieveSize>(1ULL<<25) || _factorMax>(1ULL<<32) || !_nPrimes ||
	   (_primesIndexThreshold!=_nPrimes && !_optionalPrimeLimit) ||
	   _primesIndexThreshold<=_primorialNumber || _primesIndexThreshold>_nPrimes32 || _nPrimes!=_nPrimes32 ||
	   _compactSegments || _parallelSieveParts || _sparsePrimeIndex!=_primesIndexThreshold ||
	   _periodicWordPrimeLimit || _affineWordPrimeLimit || (saturation && std::string(saturation)=="1")))
		throw std::runtime_error("Min5 requires exact pool5/7 metadata, affine uint32 prime table, optional dense prefix, word-aligned64<=S<=2^25, F<=2^32 and independent layout");
	_periodicWordTables.clear();
	uint64_t periodicTableWords=0;
	for(uint64_t i=_primorialNumber;_periodicWordPrimeLimit && i<_primesIndexThreshold && _primes32[i]<=_periodicWordPrimeLimit;++i){
		_periodicWordTables.emplace_back(_primes32[i],_modularInverses32[i],_sieveSize);
		periodicTableWords+=_periodicWordTables.back().tableWords();
	}
	HorizonNative::write("\"phase\":\"native_sieve_profile\",\"affine_roots\":"+std::string(_affineRoots?"true":"false")+
		",\"affine_prime_axis_requested\":"+std::string(nativeAffinePrimeAxisRequested()?"true":"false")+
		",\"affine_frontier_requested\":"+std::string(nativeAffineFrontierRequested()?"true":"false")+
		",\"shared_terminal_prefix_requested\":"+std::string(nativeSharedTerminalPrefixRequested()?"true":"false")+
		",\"affine_word_prime_limit\":"+std::to_string(_affineWordPrimeLimit)+
		",\"periodic_word_prime_limit\":"+std::to_string(_periodicWordPrimeLimit)+
		",\"periodic_table_words\":"+std::to_string(periodicTableWords)+
		",\"min5_admission\":"+std::string(_min5Admission?"true":"false")+
		",\"min5_mandatory_deep\":"+std::string(_min5Admission && _optionalPrimeLimit && _primesIndexThreshold<_nPrimes?"true":"false")+
		",\"optional_prime_limit\":"+std::to_string(_optionalPrimeLimit)+
		",\"optional_composite_plane_bytes_per_sieve\":"+std::to_string(_min5Admission?5*_sieveWords*8:0)+
		",\"strict_seven_admission\":"+std::string(_min5Admission?"false":"true"));
	const uint64_t factorsToEliminateEntries((_affineRoots?1:_pattern.size())*_primesIndexThreshold);
	additionalFactorsCountEstimation = ceil(static_cast<double>(_factorMax)*sumInversesOfPrimes);
	const uint64_t additionalDensityEstimate(17ULL*(additionalFactorsCountEstimation/_sieveIterations)/16ULL + 64ULL);
	uint64_t additionalFactorsEntriesPerIteration=additionalDensityEstimate;
	const bool exactSingleSegmentCapacity=_min5Admission && _sieveIterations==1;
	if(exactSingleSegmentCapacity){
		NativeAdditionalHitCapacity bound(_sieveSize,_pattern.size(),_optionalPrimeLimit,_min5Admission);
		// Actual additional range includes a prime moved here by even-index rounding.
		for(uint64_t i=_primesIndexThreshold;i<_nPrimes;++i)bound.addPrime(_getPrime(i));
		additionalFactorsEntriesPerIteration=std::max(additionalDensityEstimate,bound.entries());
	}
	_additionalFactorsCapacity=additionalFactorsEntriesPerIteration;
	HorizonNative::write("\"phase\":\"native_additional_capacity\",\"sieve_iterations\":"+std::to_string(_sieveIterations)+
		",\"additional_hit_capacity_model\":\""+(exactSingleSegmentCapacity?"exact_bound_i1":"density_estimate")+
		"\",\"additional_hit_capacity\":"+std::to_string(_additionalFactorsCapacity)+
		",\"additional_hit_density_estimate\":"+std::to_string(additionalDensityEstimate)+
		",\"additional_hit_capacity_bytes_per_segment\":"+
		std::to_string(nativeAdditionalCheckedMultiply(_additionalFactorsCapacity,sizeof(uint32_t))));
	try {
		_sieves = std::vector<Sieve>(_sieveWorkers);
		for (std::vector<Sieve>::size_type i(0) ; i < _sieves.size() ; i++) {
			_sieves[i].id = i;
			if(_sparsePrimeIndex<_primesIndexThreshold){
				if(_slabBuckets)_sieves[i].slabRoots.resize(_sieveIterations);
				else _sieves[i].sparseRoots.resize(_sieveIterations);
			}
			_sieves[i].additionalFactorsToEliminateCounts = new std::atomic<uint64_t>[_sieveIterations];
			_sieves[i].factorsTable = new uint64_t[_sieveWords];
			if(_min5Admission)for(auto& plane:_sieves[i].optionalCompositePlanes)plane.resize(_sieveWords);
			if(_parallelSieveParts)_sieves[i].parallelPlanes.assign(spatialSieve?_parallelSieveParts:_parallelSieveParts-1,
				std::vector<uint64_t>(spatialSieve?(_primesIndexThreshold+1)/2:_sieveWords));
#ifdef __SSE2__
			_sieves[i].factorsToEliminate = reinterpret_cast<uint32_t*>(new __m256i[(factorsToEliminateEntries + 7) / 8]);
#else
			_sieves[i].factorsToEliminate = new uint32_t[factorsToEliminateEntries];
#endif
			memset(_sieves[i].factorsToEliminate, 0, sizeof(uint32_t)*factorsToEliminateEntries);
			_sieves[i].additionalFactorsToEliminate = new uint32_t*[_sieveIterations];
			for (uint64_t j(0) ; j < _sieveIterations ; j++)
				_sieves[i].additionalFactorsToEliminate[j] = new uint32_t[additionalFactorsEntriesPerIteration];
		}
	}
	catch (std::bad_alloc& ba) {
		_initMessages.push_back("Unable to allocate memory for the sieves. Try to reduce the PrimeTableLimit parameter.\n"s);
		return;
	}
	// Initial guess at a value for the Target.
	_nRemainingCheckTasksTarget = 32U*_threads*_sieveWorkers;
	_inited = true;
}

void Instance::startThreads() {
	assert(_inited && !_running);
	_fixedDomainDrainRequested.store(false, std::memory_order_relaxed);
	_fixedDomainDrained.store(false, std::memory_order_relaxed);
	if (!_keepStats)
		_tupleCounts = std::vector<uint64_t>(_pattern.size() + 1, 0ULL);
	_keepStats = false;
	const unsigned capacity=NativeWorkerPlacement::configure(_threads,std::max<unsigned>(_threads,std::max(1U,std::thread::hardware_concurrency())));
	(void)NativeTraceRuntime::state(); // Validate optional diagnostic mode before spawning workers.
	HorizonNative::ifmaAvailable.store(false);HorizonNative::ifmaChecked.store(false);
	_threadBudget.start(NativeWorkerPlacement::budgetLayout.packages,NativeWorkerPlacement::budgetLayout.workers,
	                    _threads,NativeWorkerPlacement::initialBudgets);
	_running = true;
	// No task or first-touch allocation starts until every placement has been
	// acknowledged. A failed pin rolls back this generation, not the live pool.
	std::promise<bool> release;const auto gate=release.get_future().share();
	std::promise<bool> placement;const auto placed=placement.get_future().share();bool placementReleased=false;
	std::vector<std::future<NativeCpuFeatures::Features>> qualifications;
	try {
		for(uint16_t i=0;i<capacity;++i){
			std::promise<NativeCpuFeatures::Features> qualification;qualifications.push_back(qualification.get_future());
			_workerThreads.emplace_back([this,i,gate,placed,qualification=std::move(qualification)]() mutable {
				if(!placed.get())return;
				// Off-mode threads can migrate: a point CPUID observation is not a
				// certificate for every future CPU, so optional ISA paths stay off.
				workerCpuFeatures=NativeWorkerPlacement::mode=="off"?NativeCpuFeatures::Features{}:NativeCpuFeatures::detect();
				if(NativeWorkerPlacement::mode!="off"){
#ifdef HORIZON_EXTERNAL_IFMA
					const bool bridgeAvailable=horizon_ifma_admit_pinned_worker();
#else
					const bool bridgeAvailable=riecoin_ifma52::admit_pinned_worker();
#endif
					workerCpuFeatures.ifma=workerCpuFeatures.ifma&&bridgeAvailable;
				}
				qualification.set_value(workerCpuFeatures);
				if(gate.get())_doTasks(i);
			});
			if(!NativeWorkerPlacement::pinWorker(NativeWorkerPlacement::osHandle(_workerThreads.back().native_handle()),i))throw std::runtime_error("Worker core affinity was not acknowledged");
		}
		_masterThread=std::thread([this,gate]{if(gate.get())_manageTasks();});
		if(!NativeWorkerPlacement::pinManager(NativeWorkerPlacement::osHandle(_masterThread.native_handle()),_threads))throw std::runtime_error("Manager affinity was not acknowledged");
		placement.set_value(true);placementReleased=true;
		bool allIfma=true;for(auto& qualification:qualifications)allIfma&=qualification.get().ifma;
		HorizonNative::ifmaAvailable.store(allIfma);HorizonNative::ifmaChecked.store(true);
	} catch(...) {
		_running=false;_threadBudget.stop();if(!placementReleased)placement.set_value(false);release.set_value(false);
		if(_masterThread.joinable())_masterThread.join();
		for(auto& worker:_workerThreads)worker.join();_workerThreads.clear();throw;
	}
	release.set_value(true);
}

bool Instance::requestPackageThreads(const std::vector<NativeThreadBudget::Desired>& desired,uint64_t revision) {
	if(NativeWorkerPlacement::mode=="off"||!_threadBudget.request(desired,revision))return false;
	wakeBudgetWorkers();return true;
}

void Instance::stopThreads() {
	assert(_running);
	_running = false;
	_threadBudget.stop();
	wakeBudgetWorkers();
	invalidateWork();
	_tasksDoneInfos.push_front(TaskDoneInfo{Task::Type::Dummy, {}}); // Unblock if master thread stuck in blocking_pop_front().
	_masterThread.join();
	for (auto &workerThread : _workerThreads)
		workerThread.join();
	_workerThreads.clear();
	_availableJobs.clear();
	_presieveTasks.clear();
	_tasks.clear();
	_sieveAssistTasks.clear();
	_tasksDoneInfos.clear();
	for (auto &work : _works) work.clear();
}

void Instance::clear() {
	assert(_inited && !_running);
	_inited = false;
	for (auto &sieve : _sieves) {
		delete[] sieve.factorsTable;
#ifdef __SSE2__
		delete[] reinterpret_cast<__m256i*>(sieve.factorsToEliminate);
#else
		delete[] sieve.factorsToEliminate;
#endif
		for (uint64_t j(0) ; j < _sieveIterations ; j++)
			delete[] sieve.additionalFactorsToEliminate[j];
		delete[] sieve.additionalFactorsToEliminate;
		delete[] sieve.additionalFactorsToEliminateCounts;
	}
	_sieves.clear();
	_primes32.clear();
	_primes64.clear();
	_modularInverses32.clear();
	_periodicWordTables.clear();
	_modularInverses64.clear();
#ifdef __SSE2__
	_modPrecompute.clear();
#endif
	_primorialOffsets.clear();
	_primorialOffsetsU64.clear();
	_pattern.clear();
	_halfPattern.clear();
	_primorialOffsetDiff.clear();
	_patternMin.clear();
}

void Instance::_addCachedAdditionalFactorsToEliminate(Sieve& sieve, uint64_t *factorsCache, uint64_t *factorsCacheCounts, const int factorsCacheTotalCount) {
	for (uint64_t i(0) ; i < _sieveIterations ; i++) {
		const auto count=factorsCacheCounts[i];
		const auto first=sieve.additionalFactorsToEliminateCounts[i].fetch_add(count);
		if(first>_additionalFactorsCapacity || count>_additionalFactorsCapacity-first)
			throw std::runtime_error("Additional sieve hit capacity exceeded; no truncation allowed: first="+
				std::to_string(first)+", count="+std::to_string(count)+", capacity="+
				std::to_string(_additionalFactorsCapacity)+", segment="+std::to_string(i)+
				", iterations="+std::to_string(_sieveIterations));
		factorsCacheCounts[i]=first;
	}
	for (int i(0) ; i < factorsCacheTotalCount ; i++) {
		const uint64_t factor(factorsCache[i]),
		               sieveIteration(factor >> _sieveBits),
		               indexInFactorsTable(factorsCacheCounts[sieveIteration]);
		sieve.additionalFactorsToEliminate[sieveIteration][indexInFactorsTable] = factor & (_sieveSize - 1); // factor % sieveSize
		factorsCacheCounts[sieveIteration]++;
	}
	for (uint64_t i(0) ; i < _sieveIterations ; i++)
		factorsCacheCounts[i] = 0;
}

void Instance::_doPresieveTask(const Task &task) {
	const uint64_t workIndex(task.workIndex), firstPrimeIndex(task.presieve.start), lastPrimeIndex(task.presieve.end);
	const mpz_class firstCandidate(_works[workIndex].primorialMultipleStart + _primorialOffsets[0]);
	std::array<int, maxSieveWorkers> factorsCacheTotalCounts{0};
	uint64_t** factorsCacheRef(factorsCache); // On Windows, caching these thread_local pointers on the stack makes a noticeable perf difference.
	uint64_t** factorsCacheCountsRef(factorsCacheCounts);
	// Opt-in boundary change, not a population/precision change. A dense affine
	// sieve consumes only root0; a deep min5 sieve consumes only roots0/1. The
	// old loop still walked to member6 to transport fp to the next worker. Keep
	// that relation by adding the omitted diameter to the next worker's gap.
	const char* compactSetting=std::getenv("HORIZON_NATIVE_COMPACT_PRESIEVE");
	const std::array<uint64_t,7> compactOffsets{{0,2,6,8,12,18,20}};
	const std::array<uint64_t,7> compactHalf{{0,1,2,1,2,3,1}};
	bool compactPresieve=compactSetting && std::string(compactSetting)=="1" &&
		_patternCumulative.size()==compactOffsets.size() && _halfPattern.size()==compactHalf.size() &&
		std::equal(compactOffsets.begin(),compactOffsets.end(),_patternCumulative.begin()) &&
		std::equal(compactHalf.begin(),compactHalf.end(),_halfPattern.begin());
	if(compactPresieve)for(const auto gap:_primorialOffsetDiff)
		if(gap>std::numeric_limits<uint64_t>::max()-compactOffsets.back()){compactPresieve=false;break;}
#ifdef __SSE2__
	const uint64_t precompLimit(_modPrecompute.size()), tupleSize(_pattern.size());
	uint64_t avxLimit(0);
#ifdef __AVX2__
	const uint64_t avxWidth(8);
	const bool vectorPresieveAvailable=workerCpuFeatures.avx2;
#else
	const uint64_t avxWidth(4);
	const bool vectorPresieveAvailable=workerCpuFeatures.avx;
#endif
	if (vectorPresieveAvailable) {
		// The precomputed tables can be shorter than the complete uint32 prime
		// universe. Never read a vector beyond an actual table or task boundary.
		const uint64_t available=std::min({nPrimesTo2p32,precompLimit,lastPrimeIndex,
			static_cast<uint64_t>(_primes32.size()),static_cast<uint64_t>(_modularInverses32.size())});
		if(available>firstPrimeIndex)
			avxLimit=firstPrimeIndex+((available-firstPrimeIndex)/avxWidth)*avxWidth;
	}
	uint64_t nextRemainder[8];
	uint64_t nextRemainderIndex(8);
#else
	const uint64_t tupleSize(_pattern.size());
#endif
	for (uint64_t i(firstPrimeIndex) ; i < lastPrimeIndex ; i++) {
		const uint64_t p(_getPrime(i));
		const auto members=(_min5Admission || (_optionalPrimeLimit && p>_optionalPrimeLimit))?2U:_halfPattern.size();
		const std::size_t walkedMembers=compactPresieve?
			(i<_primesIndexThreshold?(_affineRoots?1U:_halfPattern.size()):members):_halfPattern.size();
		const uint64_t omittedSpan=compactPresieve?compactOffsets.back()-compactOffsets[walkedMembers-1]:0;
		uint64_t mi[4];
		mi[0] = _getModularInverse(i); // Modular inverse of the primorial: mi[0]*primorial ≡ 1 (mod p). The modularInverses were precomputed in init().
		if(!compactPresieve || walkedMembers>1) {
		mi[1] = (mi[0] << 1); // mi[i] = (2*i*mi[0]) % p for i > 0.
		if (mi[1] >= p) mi[1] -= p;
		}
		if(!compactPresieve || walkedMembers>2) {
		mi[2] = mi[1] << 1;
		if (mi[2] >= p) mi[2] -= p;
		mi[3] = mi[1] + mi[2];
		if (mi[3] >= p) mi[3] -= p;
		}
		// Compute the first eliminated primorial factor for p fp, using precomputation speed up if available.
		// fp is the solution of firstCandidate + primorial*f ≡ 0 (mod p) for 0 <= f < p: fp = (p - (firstCandidate % p))*mi[0] % p.
		// In the sieving phase, numbers of the form firstCandidate + (p*i + fp)*primorial for 0 <= i < factorMax are eliminated as they are divisible by p.
		// This is for the first number of the constellation. Later, the mi[1-3] will be used to adjust fp for the other elements of the constellation.
#ifdef __SSE2__
		uint64_t fp, cnt(0ULL), ps(0ULL);
		if (i < precompLimit) { // Assembly optimized computation of fp by Michael Bell
			bool haveRemainder(false);
			if (nextRemainderIndex < avxWidth) {
				fp = nextRemainder[nextRemainderIndex++];
				cnt = __builtin_clzll(p);
				ps = p << cnt;
				haveRemainder = true;
			}
			else if (i < avxLimit) {
				cnt = __builtin_clz(static_cast<uint32_t>(p));
				if (__builtin_clz(static_cast<uint32_t>(_primes32[i + avxWidth - 1])) == cnt) {
					uint32_t ps32[8];
					for (uint64_t j(0) ; j < avxWidth; j++) {
						ps32[j] = static_cast<uint32_t>(_primes32[i + j]) << cnt;
						nextRemainder[j] = _modularInverses32[i + j];
					}
#ifdef __AVX2__
					rie_mod_1s_2p_8times(firstCandidate.get_mpz_t()->_mp_d, firstCandidate.get_mpz_t()->_mp_size, &ps32[0], cnt, &_modPrecompute[i], &nextRemainder[0]);
#else
					rie_mod_1s_2p_4times(firstCandidate.get_mpz_t()->_mp_d, firstCandidate.get_mpz_t()->_mp_size, &ps32[0], cnt, &_modPrecompute[i], &nextRemainder[0]);
#endif
					haveRemainder = true;
					fp = nextRemainder[0];
					nextRemainderIndex = 1;
					cnt += 32ULL;
					ps = static_cast<uint64_t>(ps32[0]) << 32ULL;
				}
			}
			
			if (!haveRemainder) {
				cnt = __builtin_clzll(p);
				ps = p << cnt;
				const uint64_t remainder(rie_mod_1s_4p(firstCandidate.get_mpz_t()->_mp_d, firstCandidate.get_mpz_t()->_mp_size, ps, cnt, &_modPrecompute[i]));
				const uint64_t pa(ps - remainder);
				uint64_t r, n[2];
				umul_ppmm(n[1], n[0], pa, mi[0]);
				udiv_rnnd_preinv(r, n[1], n[0], ps, _modPrecompute[i]);
				fp = r >> cnt;
			}
		}
		else { // Basic computation of fp
			const uint64_t remainder(mpz_tdiv_ui(firstCandidate.get_mpz_t(), p)), pa(p - remainder);
			uint64_t q, n[2];
			umul_ppmm(n[1], n[0], pa, mi[0]);
			udiv_qrnnd(q, fp, n[1], n[0], p);
		}
#else
		const uint64_t remainder(mpz_tdiv_ui(firstCandidate.get_mpz_t(), p)), pa(p - remainder);
		uint64_t fp(mulMod(pa, mi[0], p)); // (pa*mi[0]) % p
#endif

		// An even split may route the final p<=cutoff through this branch.
		// Min5 may never turn its optional-member divisor into a shared veto.
		auto appendProgression=[&](unsigned worker,uint64_t root,std::size_t member) {
			static const bool audit=[] {const auto* v=std::getenv("HORIZON_NATIVE_ADMISSION_AUDIT");return v && std::string(v)=="1";}();
			if(audit) {
				mpz_class value=firstCandidate+_primorialOffsets[worker]-_primorialOffsets[0]+_primorial*u64ToMpz(root);
				for(std::size_t f=1;f<=member;++f)value+=u64ToMpz(_pattern[f]);
				const auto prime=u64ToMpz(p);
				if(!mpz_divisible_p(value.get_mpz_t(),prime.get_mpz_t()))
					throw std::runtime_error("Deep admission root lacks its exact factor witness");
			}
			return nativeRootProgression(root,p,_factorMax,[&](uint64_t hit) {
				if(factorsCacheTotalCounts[worker]>=factorsCacheSize) {
					if(!__atomic_load_n(&_works[workIndex].current,__ATOMIC_ACQUIRE))return false;
					_addCachedAdditionalFactorsToEliminate(_sieves[worker],factorsCacheRef[worker],factorsCacheCountsRef[worker],factorsCacheTotalCounts[worker]);
					factorsCacheTotalCounts[worker]=0;
				}
				factorsCacheRef[worker][factorsCacheTotalCounts[worker]++]=hit;
				++factorsCacheCountsRef[worker][hit>>_sieveBits];
				return true;
			});
		};
		// We use a macro here to ensure the compiler inlines the code, and also make it easier to early out of the function completely if the current height has changed.
#define addFactorsToEliminateForP(sieveWorkerIndex) { \
  if(i<_primesIndexThreshold) { \
    _sieves[sieveWorkerIndex].factorsToEliminate[_affineRoots?i:tupleSize*i]=fp; \
    for(std::size_t f=1;f<walkedMembers;++f) { \
      if(fp<mi[_halfPattern[f]])fp+=p; \
      fp-=mi[_halfPattern[f]]; \
      if(!_affineRoots)_sieves[sieveWorkerIndex].factorsToEliminate[tupleSize*i+f]=fp; \
    } \
  } else { \
    if(!appendProgression(sieveWorkerIndex,fp,0))return; \
    for(std::size_t f=1;f<walkedMembers;++f) { \
      if(fp<mi[_halfPattern[f]])fp+=p; \
      fp-=mi[_halfPattern[f]]; \
      if(f<members && !appendProgression(sieveWorkerIndex,fp,f))return; \
    } \
  } \
};
		addFactorsToEliminateForP(0);
		if (_sieveWorkers == 1) continue;
		
		// Recompute fp to adjust to the PrimorialOffsets of other Sieve Workers.
#ifdef __SSE2__
		uint64_t r;
#define recomputeFp(sieveWorkerIndex) {				                                      \
			const uint64_t transportGap=_primorialOffsetDiff[sieveWorkerIndex - 1]+omittedSpan; \
			if (i < precompLimit && transportGap < p) {	  \
				uint64_t n[2];                                                            \
				uint64_t os(transportGap << cnt);           \
				umul_ppmm(n[1], n[0], os, mi[0]);                                         \
				udiv_rnnd_preinv(r, n[1], n[0], ps, _modPrecompute[i]);                   \
				r >>= cnt;                                                                \
			}	                                                                          \
			else {	                                                                      \
				uint64_t q, n[2];                                                         \
				umul_ppmm(n[1], n[0], transportGap, mi[0]); \
				udiv_qrnnd(q, r, n[1], n[0], p);                                          \
			}                                                                             \
		}
		recomputeFp(1);
#else
		uint64_t r(mulMod(_primorialOffsetDiff[0]+omittedSpan, mi[0], p));
#endif
		if (fp < r) fp += p;
		fp -= r;
		addFactorsToEliminateForP(1);
		
		for (int j(2) ; j < _sieveWorkers ; j++) {
			if (_primorialOffsetDiff[j - 1] != _primorialOffsetDiff[j - 2])
#ifdef __SSE2__
				recomputeFp(j);
#else
				r = mulMod(_primorialOffsetDiff[j - 1]+omittedSpan, mi[0], p);
#endif
			if (fp < r) fp += p;
			fp -= r;
			addFactorsToEliminateForP(j);
		}
	}
	
	if (lastPrimeIndex > _primesIndexThreshold) {
		for (int j(0) ; j < _sieveWorkers ; j++) {
			if (factorsCacheTotalCounts[j] > 0) {
				_addCachedAdditionalFactorsToEliminate(_sieves[j], factorsCacheRef[j], factorsCacheCountsRef[j], factorsCacheTotalCounts[j]);
				factorsCacheTotalCounts[j] = 0;
			}
		}
	}
}

void Instance::_processSieve(uint64_t *factorsTable, uint32_t* factorsToEliminate, const uint64_t firstPrimeIndex, const uint64_t lastPrimeIndex) {
	const uint64_t tupleSize(_pattern.size());
	std::array<uint32_t, sieveCacheSize> sieveCache{0};
	uint64_t sieveCachePos(0);
	for (uint64_t i(firstPrimeIndex) ; i < lastPrimeIndex ; i++) {
		const uint32_t p(_primes32[i]);
		for (uint64_t f(0) ; f < tupleSize; f++) {
			while (factorsToEliminate[i*tupleSize + f] < _sieveSize) { // Eliminate primorial factors of the form p*m + fp for every m*p in the current table.
				_addToSieveCache(factorsTable, sieveCache, sieveCachePos, factorsToEliminate[i*tupleSize + f]);
				factorsToEliminate[i*tupleSize + f] += p; // Increment the m
			}
			factorsToEliminate[i*tupleSize + f] -= _sieveSize; // Prepare for the next iteration
		}
	}
	_endSieveCache(factorsTable, sieveCache);
}

#ifdef __SSE2__
void Instance::_processSieve6(uint64_t *factorsTable, uint32_t* factorsToEliminate, uint64_t firstPrimeIndex, const uint64_t lastPrimeIndex) { // Assembly optimized sieving for 6-tuples by Michael Bell
	assert(_pattern.size() == 6);
	assert((lastPrimeIndex & 1) == 0);
	// Already eliminate for the first prime to sieve if it is odd to align for the optimizations
	if ((firstPrimeIndex & 1) != 0) {
		for (uint64_t f(0) ; f < 6 ; f++) {
			while (factorsToEliminate[firstPrimeIndex*6 + f] < _sieveSize) {
				factorsTable[factorsToEliminate[firstPrimeIndex*6 + f] >> 6U] |= (1ULL << ((factorsToEliminate[firstPrimeIndex*6 + f] & 63U)));
				factorsToEliminate[firstPrimeIndex*6 + f] += _primes32[firstPrimeIndex];
			}
			factorsToEliminate[firstPrimeIndex*6 + f] -= _sieveSize;
		}
		firstPrimeIndex++;
	}
	xmmreg_t offsetmax;
	offsetmax.m128 = _mm_set1_epi32(_sieveSize);
	for (uint64_t i(firstPrimeIndex) ; i < lastPrimeIndex ; i += 2) {
		xmmreg_t p1, p2, p3;
		xmmreg_t factor1, factor2, factor3, nextIncr1, nextIncr2, nextIncr3;
		xmmreg_t cmpres1, cmpres2, cmpres3;
		p1.m128 = _mm_set1_epi32(_primes32[i]);
		p3.m128 = _mm_set1_epi32(_primes32[i + 1]);
		p2.m128 = _mm_castps_si128(_mm_shuffle_ps(_mm_castsi128_ps(p1.m128), _mm_castsi128_ps(p3.m128), _MM_SHUFFLE(0, 0, 0, 0)));
		factor1.m128 = _mm_load_si128(reinterpret_cast<__m128i const*>(&factorsToEliminate[i*6 + 0]));
		factor2.m128 = _mm_load_si128(reinterpret_cast<__m128i const*>(&factorsToEliminate[i*6 + 4]));
		factor3.m128 = _mm_load_si128(reinterpret_cast<__m128i const*>(&factorsToEliminate[i*6 + 8]));
		while (true) {
			cmpres1.m128 = _mm_cmpgt_epi32(offsetmax.m128, factor1.m128);
			cmpres2.m128 = _mm_cmpgt_epi32(offsetmax.m128, factor2.m128);
			cmpres3.m128 = _mm_cmpgt_epi32(offsetmax.m128, factor3.m128);
			const int mask1(_mm_movemask_epi8(cmpres1.m128));
			const int mask2(_mm_movemask_epi8(cmpres2.m128));
			const int mask3(_mm_movemask_epi8(cmpres3.m128));
			if ((mask1 == 0) && (mask2 == 0) && (mask3 == 0)) break;
			if (mask1 & 0x0008) factorsTable[factor1.v[0] >> 6] |= (1ULL << (factor1.v[0] & 63ULL));
			if (mask1 & 0x0080) factorsTable[factor1.v[1] >> 6] |= (1ULL << (factor1.v[1] & 63ULL));
			if (mask1 & 0x0800) factorsTable[factor1.v[2] >> 6] |= (1ULL << (factor1.v[2] & 63ULL));
			if (mask1 & 0x8000) factorsTable[factor1.v[3] >> 6] |= (1ULL << (factor1.v[3] & 63ULL));
			if (mask2 & 0x0008) factorsTable[factor2.v[0] >> 6] |= (1ULL << (factor2.v[0] & 63ULL));
			if (mask2 & 0x0080) factorsTable[factor2.v[1] >> 6] |= (1ULL << (factor2.v[1] & 63ULL));
			if (mask2 & 0x0800) factorsTable[factor2.v[2] >> 6] |= (1ULL << (factor2.v[2] & 63ULL));
			if (mask2 & 0x8000) factorsTable[factor2.v[3] >> 6] |= (1ULL << (factor2.v[3] & 63ULL));
			if (mask3 & 0x0008) factorsTable[factor3.v[0] >> 6] |= (1ULL << (factor3.v[0] & 63ULL));
			if (mask3 & 0x0080) factorsTable[factor3.v[1] >> 6] |= (1ULL << (factor3.v[1] & 63ULL));
			if (mask3 & 0x0800) factorsTable[factor3.v[2] >> 6] |= (1ULL << (factor3.v[2] & 63ULL));
			if (mask3 & 0x8000) factorsTable[factor3.v[3] >> 6] |= (1ULL << (factor3.v[3] & 63ULL));
			nextIncr1.m128 = _mm_and_si128(cmpres1.m128, p1.m128);
			nextIncr2.m128 = _mm_and_si128(cmpres2.m128, p2.m128);
			nextIncr3.m128 = _mm_and_si128(cmpres3.m128, p3.m128);
			factor1.m128 = _mm_add_epi32(factor1.m128, nextIncr1.m128);
			factor2.m128 = _mm_add_epi32(factor2.m128, nextIncr2.m128);
			factor3.m128 = _mm_add_epi32(factor3.m128, nextIncr3.m128);
		}
		factor1.m128 = _mm_sub_epi32(factor1.m128, offsetmax.m128);
		factor2.m128 = _mm_sub_epi32(factor2.m128, offsetmax.m128);
		factor3.m128 = _mm_sub_epi32(factor3.m128, offsetmax.m128);
		_mm_store_si128(reinterpret_cast<__m128i*>(&factorsToEliminate[i*6 + 0]), factor1.m128);
		_mm_store_si128(reinterpret_cast<__m128i*>(&factorsToEliminate[i*6 + 4]), factor2.m128);
		_mm_store_si128(reinterpret_cast<__m128i*>(&factorsToEliminate[i*6 + 8]), factor3.m128);
	}
}

void Instance::_processSieve7(uint64_t *factorsTable, uint32_t* factorsToEliminate, uint64_t firstPrimeIndex, const uint64_t lastPrimeIndex) { // Assembly optimized sieving for 7-tuples by Michael Bell
	assert(_pattern.size() == 7);
	std::array<uint32_t, sieveCacheSize> sieveCache{0};
	uint64_t sieveCachePos(0);
	xmmreg_t offsetmax;
	offsetmax.m128 = _mm_set1_epi32(_sieveSize);
	for (uint64_t i(firstPrimeIndex) ; i < lastPrimeIndex ; i += 1) {
		xmmreg_t p1;
		xmmreg_t factor1, factor2, nextIncr1, nextIncr2;
		xmmreg_t cmpres1, cmpres2;
		p1.m128 = _mm_set1_epi32(_primes32[i]);
		factor1.m128 = _mm_loadu_si128(reinterpret_cast<__m128i const*>(&factorsToEliminate[i*7 + 0]));
		factor2.m128 = _mm_loadu_si128(reinterpret_cast<__m128i const*>(&factorsToEliminate[i*7 + 3]));
		while (true) {
			cmpres1.m128 = _mm_cmpgt_epi32(offsetmax.m128, factor1.m128);
			cmpres2.m128 = _mm_cmpgt_epi32(offsetmax.m128, factor2.m128);
			const int mask1(_mm_movemask_epi8(cmpres1.m128));
			const int mask2(_mm_movemask_epi8(cmpres2.m128));
			if ((mask1 == 0) && (mask2 == 0)) break;
			if (mask1 & 0x0008) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor1.v[0]);
			if (mask1 & 0x0080) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor1.v[1]);
			if (mask1 & 0x0800) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor1.v[2]);
			if (mask1 & 0x8000) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor1.v[3]);
			if (mask2 & 0x0080) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor2.v[1]);
			if (mask2 & 0x0800) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor2.v[2]);
			if (mask2 & 0x8000) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor2.v[3]);
			nextIncr1.m128 = _mm_and_si128(cmpres1.m128, p1.m128);
			nextIncr2.m128 = _mm_and_si128(cmpres2.m128, p1.m128);
			factor1.m128 = _mm_add_epi32(factor1.m128, nextIncr1.m128);
			factor2.m128 = _mm_add_epi32(factor2.m128, nextIncr2.m128);
		}
		factor1.m128 = _mm_sub_epi32(factor1.m128, offsetmax.m128);
		factor2.m128 = _mm_sub_epi32(factor2.m128, offsetmax.m128);
		_mm_storeu_si128(reinterpret_cast<__m128i*>(&factorsToEliminate[i*7 + 0]), factor1.m128);
		_mm_storeu_si128(reinterpret_cast<__m128i*>(&factorsToEliminate[i*7 + 3]), factor2.m128);
	}
	_endSieveCache(factorsTable, sieveCache);
}

void Instance::_processSieve8(uint64_t *factorsTable, uint32_t* factorsToEliminate, uint64_t firstPrimeIndex, const uint64_t lastPrimeIndex) { // Assembly optimized sieving for 8-tuples by Michael Bell
	assert(_pattern.size() == 8);
	std::array<uint32_t, sieveCacheSize> sieveCache{0};
	uint64_t sieveCachePos(0);
	xmmreg_t offsetmax;
	offsetmax.m128 = _mm_set1_epi32(_sieveSize);
	for (uint64_t i(firstPrimeIndex) ; i < lastPrimeIndex ; i += 1) {
		xmmreg_t p1;
		xmmreg_t factor1, factor2, nextIncr1, nextIncr2;
		xmmreg_t cmpres1, cmpres2;
		p1.m128 = _mm_set1_epi32(_primes32[i]);
		factor1.m128 = _mm_load_si128(reinterpret_cast<__m128i const*>(&factorsToEliminate[i*8 + 0]));
		factor2.m128 = _mm_load_si128(reinterpret_cast<__m128i const*>(&factorsToEliminate[i*8 + 4]));
		while (true) {
			cmpres1.m128 = _mm_cmpgt_epi32(offsetmax.m128, factor1.m128);
			cmpres2.m128 = _mm_cmpgt_epi32(offsetmax.m128, factor2.m128);
			const int mask1(_mm_movemask_epi8(cmpres1.m128));
			const int mask2(_mm_movemask_epi8(cmpres2.m128));
			if ((mask1 == 0) && (mask2 == 0)) break;
			if (mask1 & 0x0008) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor1.v[0]);
			if (mask1 & 0x0080) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor1.v[1]);
			if (mask1 & 0x0800) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor1.v[2]);
			if (mask1 & 0x8000) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor1.v[3]);
			if (mask2 & 0x0008) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor2.v[0]);
			if (mask2 & 0x0080) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor2.v[1]);
			if (mask2 & 0x0800) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor2.v[2]);
			if (mask2 & 0x8000) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor2.v[3]);
			nextIncr1.m128 = _mm_and_si128(cmpres1.m128, p1.m128);
			nextIncr2.m128 = _mm_and_si128(cmpres2.m128, p1.m128);
			factor1.m128 = _mm_add_epi32(factor1.m128, nextIncr1.m128);
			factor2.m128 = _mm_add_epi32(factor2.m128, nextIncr2.m128);
		}
		factor1.m128 = _mm_sub_epi32(factor1.m128, offsetmax.m128);
		factor2.m128 = _mm_sub_epi32(factor2.m128, offsetmax.m128);
		_mm_store_si128(reinterpret_cast<__m128i*>(&factorsToEliminate[i*8 + 0]), factor1.m128);
		_mm_store_si128(reinterpret_cast<__m128i*>(&factorsToEliminate[i*8 + 4]), factor2.m128);
	}
	_endSieveCache(factorsTable, sieveCache);
}

#ifdef __AVX2__
void Instance::_processSieve7_avx2(uint64_t *factorsTable, uint32_t* factorsToEliminate, uint64_t firstPrimeIndex, const uint64_t lastPrimeIndex) { // Assembly optimized sieving for 7-tuples by Michael Bell
	assert(_pattern.size() == 7);
	std::array<uint32_t, sieveCacheSize> sieveCache{0};
	uint64_t sieveCachePos(0);
	assert((lastPrimeIndex & 1) == 0);
	// Already eliminate for the first prime to sieve if it is odd to align for the optimizations
	if ((firstPrimeIndex & 1) != 0) {
		for (uint64_t f(0) ; f < 7 ; f++) {
			while (factorsToEliminate[firstPrimeIndex*7 + f] < _sieveSize) {
				_addToSieveCache(factorsTable, sieveCache, sieveCachePos, factorsToEliminate[firstPrimeIndex*7 + f]);
				factorsToEliminate[firstPrimeIndex*7 + f] += _primes32[firstPrimeIndex];
			}
			factorsToEliminate[firstPrimeIndex*7 + f] -= _sieveSize;
		}
		firstPrimeIndex++;
	}
	
	ymmreg_t offsetmax;
	offsetmax.m256 = _mm256_set1_epi32(_sieveSize);
	ymmreg_t storemask;
	storemask.m256 = _mm256_set1_epi32(0xffffffff);
	storemask.v[0] = 0;
	for (uint64_t i(firstPrimeIndex) ; i < lastPrimeIndex ; i += 2) {
		ymmreg_t p1, p2;
		ymmreg_t factor1, factor2, nextIncr1, nextIncr2;
		ymmreg_t cmpres1, cmpres2;
		p1.m256 = _mm256_set1_epi32(_primes32[i]);
		p2.m256 = _mm256_set1_epi32(_primes32[i + 1]);
		factor1.m256 = _mm256_loadu_si256(reinterpret_cast<__m256i const*>(&factorsToEliminate[i*7 + 0]));
		factor2.m256 = _mm256_loadu_si256(reinterpret_cast<__m256i const*>(&factorsToEliminate[i*7 + 6]));
		while (true) {
			cmpres1.m256 = _mm256_cmpgt_epi32(offsetmax.m256, factor1.m256);
			cmpres2.m256 = _mm256_cmpgt_epi32(offsetmax.m256, factor2.m256);
			const int mask1(_mm256_movemask_epi8(cmpres1.m256));
			const int mask2(_mm256_movemask_epi8(cmpres2.m256));
			if ((mask1 == 0) && (mask2 == 0)) break;
			if (mask1 & 0x00000008) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor1.v[0]);
			if (mask1 & 0x00000080) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor1.v[1]);
			if (mask1 & 0x00000800) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor1.v[2]);
			if (mask1 & 0x00008000) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor1.v[3]);
			if (mask1 & 0x00080000) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor1.v[4]);
			if (mask1 & 0x00800000) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor1.v[5]);
			if (mask1 & 0x08000000) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor1.v[6]);
			if (mask2 & 0x00000080) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor2.v[1]);
			if (mask2 & 0x00000800) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor2.v[2]);
			if (mask2 & 0x00008000) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor2.v[3]);
			if (mask2 & 0x00080000) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor2.v[4]);
			if (mask2 & 0x00800000) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor2.v[5]);
			if (mask2 & 0x08000000) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor2.v[6]);
			if (mask2 & 0x80000000) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor2.v[7]);
			nextIncr1.m256 = _mm256_and_si256(cmpres1.m256, p1.m256);
			nextIncr2.m256 = _mm256_and_si256(cmpres2.m256, p2.m256);
			factor1.m256 = _mm256_add_epi32(factor1.m256, nextIncr1.m256);
			factor2.m256 = _mm256_add_epi32(factor2.m256, nextIncr2.m256);
		}
		factor1.m256 = _mm256_sub_epi32(factor1.m256, offsetmax.m256);
		factor2.m256 = _mm256_sub_epi32(factor2.m256, offsetmax.m256);
		_mm256_storeu_si256(reinterpret_cast<__m256i*>(&factorsToEliminate[i*7 + 0]), factor1.m256);
		_mm256_maskstore_epi32(reinterpret_cast<int*>(&factorsToEliminate[i*7 + 6]), storemask.m256, factor2.m256);
	}
	_endSieveCache(factorsTable, sieveCache);
}

void Instance::_processSieve8_avx2(uint64_t *factorsTable, uint32_t* factorsToEliminate, uint64_t firstPrimeIndex, const uint64_t lastPrimeIndex) { // Assembly optimized sieving for 8-tuples by Michael Bell
	assert(_pattern.size() == 8);
	std::array<uint32_t, sieveCacheSize> sieveCache{0};
	uint64_t sieveCachePos(0);

	assert((lastPrimeIndex & 1) == 0);
	// Already eliminate for the first prime to sieve if it is odd to align for the optimizations
	if ((firstPrimeIndex & 1) != 0) {
		for (uint64_t f(0) ; f < 8 ; f++) {
			while (factorsToEliminate[firstPrimeIndex*8 + f] < _sieveSize) {
				_addToSieveCache(factorsTable, sieveCache, sieveCachePos, factorsToEliminate[firstPrimeIndex*8 + f]);
				factorsToEliminate[firstPrimeIndex*8 + f] += _primes32[firstPrimeIndex];
			}
			factorsToEliminate[firstPrimeIndex*8 + f] -= _sieveSize;
		}
		firstPrimeIndex++;
	}

	ymmreg_t offsetmax;
	offsetmax.m256 = _mm256_set1_epi32(_sieveSize);
	for (uint64_t i(firstPrimeIndex) ; i < lastPrimeIndex ; i += 2) {
		ymmreg_t p1, p2;
		ymmreg_t factor1, factor2, nextIncr1, nextIncr2;
		ymmreg_t cmpres1, cmpres2;
		p1.m256 = _mm256_set1_epi32(_primes32[i]);
		p2.m256 = _mm256_set1_epi32(_primes32[i + 1]);
		factor1.m256 = _mm256_load_si256(reinterpret_cast<__m256i const*>(&factorsToEliminate[i*8 + 0]));
		factor2.m256 = _mm256_load_si256(reinterpret_cast<__m256i const*>(&factorsToEliminate[i*8 + 8]));
		while (true) {
			cmpres1.m256 = _mm256_cmpgt_epi32(offsetmax.m256, factor1.m256);
			cmpres2.m256 = _mm256_cmpgt_epi32(offsetmax.m256, factor2.m256);
			const int mask1(_mm256_movemask_epi8(cmpres1.m256));
			const int mask2(_mm256_movemask_epi8(cmpres2.m256));
			if ((mask1 == 0) && (mask2 == 0)) break;
			if (mask1 & 0x00000008) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor1.v[0]);
			if (mask1 & 0x00000080) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor1.v[1]);
			if (mask1 & 0x00000800) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor1.v[2]);
			if (mask1 & 0x00008000) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor1.v[3]);
			if (mask1 & 0x00080000) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor1.v[4]);
			if (mask1 & 0x00800000) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor1.v[5]);
			if (mask1 & 0x08000000) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor1.v[6]);
			if (mask1 & 0x80000000) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor1.v[7]);
			if (mask2 & 0x00000008) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor2.v[0]);
			if (mask2 & 0x00000080) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor2.v[1]);
			if (mask2 & 0x00000800) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor2.v[2]);
			if (mask2 & 0x00008000) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor2.v[3]);
			if (mask2 & 0x00080000) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor2.v[4]);
			if (mask2 & 0x00800000) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor2.v[5]);
			if (mask2 & 0x08000000) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor2.v[6]);
			if (mask2 & 0x80000000) _addToSieveCache(factorsTable, sieveCache, sieveCachePos, factor2.v[7]);
			nextIncr1.m256 = _mm256_and_si256(cmpres1.m256, p1.m256);
			nextIncr2.m256 = _mm256_and_si256(cmpres2.m256, p2.m256);
			factor1.m256 = _mm256_add_epi32(factor1.m256, nextIncr1.m256);
			factor2.m256 = _mm256_add_epi32(factor2.m256, nextIncr2.m256);
		}
		factor1.m256 = _mm256_sub_epi32(factor1.m256, offsetmax.m256);
		factor2.m256 = _mm256_sub_epi32(factor2.m256, offsetmax.m256);
		_mm256_store_si256(reinterpret_cast<__m256i*>(&factorsToEliminate[i*8 + 0]), factor1.m256);
		_mm256_store_si256(reinterpret_cast<__m256i*>(&factorsToEliminate[i*8 + 8]), factor2.m256);
	}
	_endSieveCache(factorsTable, sieveCache);
}
#endif
#endif

void Instance::_processAffineSieve7(uint64_t* plane,uint32_t* roots,uint64_t begin,uint64_t end) {
	std::array<uint32_t,sieveCacheSize> cache{};
	uint64_t cachePos=0;
	if(nativeAffineFrontierRequested())
		affine_prime_axis_frontier_v1::sieve(roots,_primes32.data(),_modularInverses32.data(),begin,end,_sieveSize,
			affine_prime_axis_v1::supported_offsets,affine_prime_axis_v1::Strategy::strict_seven,
			[&](uint32_t at,uint64_t,unsigned){_addToSieveCache(plane,cache,cachePos,at);});
	else if(nativeAffinePrimeAxisRequested())
		affine_prime_axis_v1::sieve(roots,_primes32.data(),_modularInverses32.data(),begin,end,_sieveSize,
			affine_prime_axis_v1::supported_offsets,affine_prime_axis_v1::Strategy::strict_seven,
			[&](uint32_t at,uint64_t,unsigned){_addToSieveCache(plane,cache,cachePos,at);});
	else for(uint64_t i=begin;i<end;++i)
		roots[i]=nativeAffineSieve7(roots[i],_primes32[i],_modularInverses32[i],_sieveSize,
			[&](uint64_t at,unsigned){_addToSieveCache(plane,cache,cachePos,uint32_t(at));});
	_endSieveCache(plane,cache);
}

void Instance::_processSharedTerminalRange(uint64_t* plane,uint32_t* roots,uint64_t begin,uint64_t end,const uint32_t* dead) {
	std::array<uint32_t,sieveCacheSize> cache{};uint64_t cachePos=0;
	affine_prime_axis_frontier_v1::sieve(roots,_primes32.data(),_modularInverses32.data(),begin,end,_sieveSize,
		affine_prime_axis_v1::supported_offsets,affine_prime_axis_v1::Strategy::strict_seven,
		[&](uint32_t at,uint64_t,unsigned){_addToSieveCache(plane,cache,cachePos,at);},dead);
	_endSieveCache(plane,cache);
}

void Instance::_processAffineWords7(uint64_t* plane,uint32_t* roots,uint64_t begin,uint64_t end) {
	uint64_t i=begin;
	// A separate gated method keeps the baseline's frame and hit-cache unchanged.
	// Flush word masks before handing large primes to the established prefetch ring.
	{
		NativeWordStrikeCache<sieveCacheSize> words;
		for(;i<end && _primes32[i]<=_affineWordPrimeLimit;++i)
			roots[i]=nativeAffineWords7(roots[i],_primes32[i],_modularInverses32[i],_sieveSize,
				[&](uint64_t word,uint64_t mask){words.add(plane,uint32_t(word),mask);});
		words.finish(plane);
	}
	if(i<end)_processAffineSieve7(plane,roots,i,end);
}

void Instance::_processPeriodicWords7(uint64_t* plane,uint32_t* roots,uint64_t begin,uint64_t end) {
	uint64_t i=begin;
	const uint64_t tableEnd=_primorialNumber+_periodicWordTables.size();
	for(;i<end && i<tableEnd;++i)
		roots[i]=_periodicWordTables[i-_primorialNumber].apply(roots[i],plane);
	if(i<end)_processAffineSieve7(plane,roots,i,end);
}

void Instance::_processMin5Sieve7(Sieve& sieve,uint64_t begin,uint64_t end) {
	std::array<uint64_t*,6> planes{sieve.factorsTable};
	for(unsigned member=0;member<5;++member)planes[member+1]=sieve.optionalCompositePlanes[member].data();
	nativeMin5Sieve7(planes,sieve.factorsToEliminate,_primes32.data(),_modularInverses32.data(),begin,end,_sieveSize);
}

void Instance::_processDenseRange(uint64_t* plane,uint32_t* roots,uint64_t begin,uint64_t end) {
	if(begin>=end)return;
	if(_affineRoots){
		if(_periodicWordPrimeLimit)_processPeriodicWords7(plane,roots,begin,end);
		else if(_affineWordPrimeLimit)_processAffineWords7(plane,roots,begin,end);
		else _processAffineSieve7(plane,roots,begin,end);
		return;
	}
#ifdef __SSE2__
	if(_pattern.size()==6)_processSieve6(plane,roots,begin,end);
	else if(_pattern.size()==7) {
#ifdef __AVX2__
		_processSieve7_avx2(plane,roots,begin,end);
#else
		_processSieve7(plane,roots,begin,end);
#endif
	} else if(_pattern.size()==8) {
#ifdef __AVX2__
		_processSieve8_avx2(plane,roots,begin,end);
#else
		_processSieve8(plane,roots,begin,end);
#endif
	} else _processSieve(plane,roots,begin,end);
#else
	_processSieve(plane,roots,begin,end);
#endif
}

void Instance::_doSievePartTask(Task task,bool cooperative) {
	Sieve& sieve(_sieves[task.sieve.id]);
	const unsigned part=task.sieve.part;
	static const bool spatial=std::getenv("HORIZON_NATIVE_SPATIAL_SIEVE") && std::string(std::getenv("HORIZON_NATIVE_SPATIAL_SIEVE"))=="1";
	if(spatial) {
		const uint64_t words=_sieveWords/_parallelSieveParts,span=words*64,origin=part*span;
		uint64_t* plane=sieve.factorsTable+part*words;
		auto& shifts=sieve.parallelPlanes[part];
		memset(plane,0,words*sizeof(uint64_t));
		std::array<uint32_t,sieveCacheSize> cache{};uint64_t cursor=0;
		for(uint64_t i=_primorialNumber;i<_primesIndexThreshold;++i) {
			if((i&4095)==0 && !__atomic_load_n(&_works[task.workIndex].current,__ATOMIC_ACQUIRE))break;
			const uint32_t p=_primes32[i];const unsigned bit=(i&1)*32;
			const uint32_t shift=task.sieve.iteration==0?(origin<p?origin:origin%p):uint32_t(shifts[i/2]>>bit);
			const uint32_t step=uint32_t(_parallelSieveBounds[i/2]>>bit);
			uint64_t next=uint64_t(shift)+step;if(next>=p)next-=p;
			const uint64_t mask=uint64_t(UINT32_MAX)<<bit;
			shifts[i/2]=(shifts[i/2]&~mask)|(uint64_t(next)<<bit);
			// Presieve roots stay immutable throughout the work. Each owner
			// translates them to its interval using one shared shift per prime.
			// The next segment advances that shift by S mod p, not each root.
#ifdef __AVX2__
			if(_pattern.size()>=6 && _pattern.size()<=8 && uint64_t(p)+span<(1ULL<<31)) {
				const auto lanes=_mm256_cmpgt_epi32(_mm256_set1_epi32(int(_pattern.size())),_mm256_setr_epi32(0,1,2,3,4,5,6,7));
				const auto raw=_mm256_maskload_epi32(reinterpret_cast<const int*>(sieve.factorsToEliminate+i*_pattern.size()),lanes);
				const auto delta=_mm256_set1_epi32(shift),prime=_mm256_set1_epi32(p),limit=_mm256_set1_epi32(span);
				auto hits=_mm256_add_epi32(_mm256_sub_epi32(raw,delta),_mm256_and_si256(_mm256_cmpgt_epi32(delta,raw),prime));
				for(;;) {
					const auto active=_mm256_and_si256(_mm256_cmpgt_epi32(limit,hits),lanes);
					unsigned mask=_mm256_movemask_ps(_mm256_castsi256_ps(active));if(!mask)break;
					alignas(32) uint32_t positions[8];_mm256_store_si256(reinterpret_cast<__m256i*>(positions),hits);
					while(mask){const unsigned lane=__builtin_ctz(mask);mask&=mask-1;_addToSieveCache(plane,cache,cursor,positions[lane]);}
					hits=_mm256_add_epi32(hits,_mm256_and_si256(active,prime));
				}
				continue;
			}
#endif
			for(size_t member=0;member<_pattern.size();++member) {
				const uint32_t root=sieve.factorsToEliminate[i*_pattern.size()+member];
				uint64_t hit=root>=shift?root-shift:uint64_t(root)+p-shift;
				for(;hit<span;hit+=p)_addToSieveCache(plane,cache,cursor,uint32_t(hit));
			}
		}
		_endSieveCache(plane,cache);
		// Each spatial owner is now an independent producer chain. It can
		// publish verified-sieve candidates without waiting for the other
		// three intervals, then yields behind ready Check work. Roots are
		// immutable; only its own shifts/bitmap interval are reused.
		const auto current=[&]{return __atomic_load_n(&_works[task.workIndex].current,__ATOMIC_ACQUIRE);};
		if(current()) {
			if(task.sieve.iteration==0){std::lock_guard<std::mutex> ready(sieve.presieveLock);}
			cache.fill(0);cursor=0;
			const uint64_t count=sieve.additionalFactorsToEliminateCounts[task.sieve.iteration];
			for(uint64_t i=0;i<count;++i) {
				const uint64_t hit=sieve.additionalFactorsToEliminate[task.sieve.iteration][i];
				if(hit>=origin && hit<origin+span)_addToSieveCache(plane,cache,cursor,uint32_t(hit-origin));
			}
			_endSieveCache(plane,cache);
			if(current()) {
				if(const char* audit=std::getenv("HORIZON_NATIVE_SIEVE_AUDIT"))if(*audit) {
					std::lock_guard<std::mutex> guard(HorizonNative::mutex);
					const auto digest=sha256(reinterpret_cast<const uint8_t*>(plane),uint32_t(words*8));
					std::ofstream out(audit,std::ios::app);
					out<<_works[task.workIndex].job.id<<":"<<sieve.id<<":"<<task.sieve.iteration<<":"<<part<<":"<<v8ToHexStr(a8ToV8(digest))<<"\n";
				}
				Task check{Task::Type::Check,task.workIndex,{}};
				check.check.offsetId=sieve.id;check.check.factorStart=task.sieve.iteration*_sieveSize+origin;check.check.nCandidates=0;
				for(uint64_t word=0;word<words && current();++word) {
					uint64_t live=~plane[word];
					while(live) {
						check.check.factorOffsets[check.check.nCandidates++]=uint32_t(word*64+__builtin_ctzll(live));live&=live-1;
						if(check.check.nCandidates==maxCandidatesPerCheckTask) {
							_works[task.workIndex].nRemainingCheckTasks++;_tasks.push_back(check);check.check.nCandidates=0;
						}
					}
				}
				if(current() && check.check.nCandidates) {
					_works[task.workIndex].nRemainingCheckTasks++;_tasks.push_back(check);
				}
			}
		}
		if(current() && task.sieve.iteration+1<_sieveIterations) {
			++task.sieve.iteration;
			_tasks.push_back(task); // never preempt all Check workers with push_front
			return;
		}
		if(sieve.parallelRemaining.fetch_sub(1,std::memory_order_acq_rel)==1)
			_tasksDoneInfos.push_back(TaskDoneInfo{Task::Type::Sieve,{}});
		return;
	} else {
		NativeTraceRuntime::Span partSpan(20);
		struct ResumeTrace {
			bool active;unsigned part;
			ResumeTrace(bool resumed,unsigned p):active(resumed),part(p){if(active)NativeTraceRuntime::event(22,0,part);}
			~ResumeTrace(){if(active)NativeTraceRuntime::event(22,1,part);}
		} resumeTrace(task.sieve.partStarted,part);
		uint64_t* plane=part?sieve.parallelPlanes[part-1].data():sieve.factorsTable;
		const uint32_t* terminalDead=nativeSharedTerminalPrefixRequested()?
			sieve.terminalPrefix.checked(sieve.factorsTable,_sieveWords,task.workIndex,task.sieve.iteration,_works[task.workIndex].job.id):nullptr;
		if(!task.sieve.partStarted) {
			// Part0 retains the captured prefix; other planes start independently zero.
			if(part || !terminalDead)memset(plane,0,sizeof(uint64_t)*_sieveWords);
			task.sieve.partStarted=true;
			task.sieve.nextPrime=_parallelSieveBounds[part];
		}
		const uint64_t end=_parallelSieveBounds[part+1];
		if(__atomic_load_n(&_works[task.workIndex].current,__ATOMIC_ACQUIRE)) {
			if(cooperative && _assistQuantumUs) {
				const auto deadline=std::chrono::steady_clock::now()+std::chrono::microseconds(_assistQuantumUs);
				while(task.sieve.nextPrime<end) {
					const uint64_t next=std::min(end,task.sieve.nextPrime+256);
					if(terminalDead)_processSharedTerminalRange(plane,sieve.factorsToEliminate,task.sieve.nextPrime,next,terminalDead);
					else _processDenseRange(plane,sieve.factorsToEliminate,task.sieve.nextPrime,next);
					task.sieve.nextPrime=next;
					if(!__atomic_load_n(&_works[task.workIndex].current,__ATOMIC_ACQUIRE))break;
					if(next<end && std::chrono::steady_clock::now()>=deadline) {
						// Partial roots/plane remain uniquely owned by this continuation.
						// Publish it BEFORE retiring the current tracked owner. Wake a
						// worker blocked on the normal queue, including budget reductions.
						if(_assistFusedQueue)_tasks.push_assist_back(task);
						else {
							_sieveAssistTasks.push_back(task);
							_tasks.push_back(Task{Task::Type::Dummy,0,{}});
						}
						// Closed-fixture race probe only. After publication no roots,
						// cursor, plane or completion count may be touched by this owner.
						static const bool holdProbe=std::getenv("HORIZON_NATIVE_ASSIST_YIELD_HOLD_TEST") &&
							std::string(std::getenv("HORIZON_NATIVE_ASSIST_YIELD_HOLD_TEST"))=="1";
						static std::atomic<bool> holdUsed{false};
						if(holdProbe && !holdUsed.exchange(true,std::memory_order_acq_rel)) {
							NativeTraceRuntime::event(23,0,part);
							std::this_thread::sleep_for(20ms);
							NativeTraceRuntime::event(23,1,part);
						}
						return; // no completion decrement or bitmap publication yet
					}
				}
			} else {
				if(terminalDead)_processSharedTerminalRange(plane,sieve.factorsToEliminate,task.sieve.nextPrime,end,terminalDead);
				else _processDenseRange(plane,sieve.factorsToEliminate,task.sieve.nextPrime,end);
				task.sieve.nextPrime=end;
			}
		}
	}
	// Each root range and bitmap has exactly one writer. The final acq_rel
	// decrement acquires all completed planes before their exact OR-union.
	// Only this last worker publishes the original Sieve completion receipt.
	if(sieve.parallelRemaining.fetch_sub(1,std::memory_order_acq_rel)==1) {
		if(!spatial && __atomic_load_n(&_works[task.workIndex].current,__ATOMIC_ACQUIRE)) {
			NativeTraceRuntime::Span unionSpan(21);
			for(const auto& shard:sieve.parallelPlanes)
				for(uint64_t w=0;w<_sieveWords;++w)sieve.factorsTable[w]|=shard[w];
		}
		task.type=Task::Type::Sieve;task.sieve.denseReady=true;
		_doSieveTask(task);
	}
}

void Instance::_doSieveTask(Task task) {
	Sieve& sieve(_sieves[task.sieve.id]);
	std::unique_lock<std::mutex> presieveLock(sieve.presieveLock, std::defer_lock);
	const uint64_t workIndex(task.workIndex), sieveIteration(task.sieve.iteration), firstPrimeIndex(_primorialNumber);
	std::array<uint32_t, sieveCacheSize> sieveCache{0};
	uint64_t sieveCachePos(0);
	Task checkTask{Task::Type::Check, workIndex, {}};
	HorizonNative::Min5ClassBins packetClasses{};
	
	if (!__atomic_load_n(&_works[workIndex].current,__ATOMIC_ACQUIRE)) // Abort Sieve Task if new block (but count as Task done)
		goto sieveEnd;
	
	if(_parallelSieveParts && !task.sieve.denseReady) {
		if(nativeSharedTerminalPrefixRequested()) {
			// Single prefix owner finishes/flushes BEFORE publishing any tail task.
			// Queue publication carries immutable certificate+epoch to the helpers.
			{ NativeTraceRuntime::Span prefixSpan(24);
				memset(sieve.factorsTable,0,sizeof(uint64_t)*_sieveWords);
				_processDenseRange(sieve.factorsTable,sieve.factorsToEliminate,firstPrimeIndex,_parallelSieveBounds.front());
			}
			{ NativeTraceRuntime::Span captureSpan(25);
				sieve.terminalPrefix.capture(sieve.factorsTable,_sieveWords,workIndex,sieveIteration,_works[workIndex].job.id);
			}
			if(!__atomic_load_n(&_works[workIndex].current,__ATOMIC_ACQUIRE))goto sieveEnd;
		}
		sieve.parallelRemaining.store(_parallelSieveParts,std::memory_order_relaxed);
		if(_assistSieve) {
			// Only idle consumers may claim these helpers. Each range is offered
			// once, and dequeue plus ownership is indivisible under the queue lock.
			for(unsigned part=1;part<_parallelSieveParts;++part) {
				Task sub=task;sub.type=Task::Type::SievePart;sub.sieve.part=part;
				if(_assistFusedQueue)_tasks.push_assist_back(sub);
				else {
					_sieveAssistTasks.push_back(sub);
					_tasks.push_back(Task{Task::Type::Dummy,0,{}}); // legacy wake bridge
				}
			}
			Task sub=task;sub.type=Task::Type::SievePart;sub.sieve.part=0;
			_doSievePartTask(sub); // producer never waits for helpers
			for(unsigned claim=1;claim<_parallelSieveParts;++claim) {
				if(!(_assistFusedQueue?_tasks.try_pop_assist_tracked(sub):_sieveAssistTasks.try_pop_front_tracked(sub)))break;
				NativeTraceRuntime::setContext(sub.workIndex);
				_doSievePartTask(sub);
				if(_assistFusedQueue)_tasks.retire_tracked();else _sieveAssistTasks.retire_tracked();
			}
			NativeTraceRuntime::setContext(task.workIndex);
			return;
		}
		for(unsigned part=0;part<_parallelSieveParts;++part) {
			Task sub=task;sub.type=Task::Type::SievePart;sub.sieve.part=part;
			_tasks.push_front(sub);
		}
		return;
	}
	if(!task.sieve.denseReady)memset(sieve.factorsTable, 0, sizeof(uint64_t)*_sieveWords);
	// Large-prime root events are visited only in segments they actually hit.
	// The roots remain absolute here; the dense prefix retains its relative ABI.
	if(_sparsePrimeIndex<_primesIndexThreshold && _slabBuckets){
		if(sieveIteration==0){
			sieve.slabRoots.clear();
			for(uint64_t i=_sparsePrimeIndex;i<_primesIndexThreshold;++i){
				if((i&4095)==0 && !__atomic_load_n(&_works[workIndex].current,__ATOMIC_ACQUIRE))goto sieveEnd;
				for(uint64_t f=0;f<_pattern.size();++f){
					const uint64_t root=sieve.factorsToEliminate[i*_pattern.size()+f];
					if(root<_factorMax)sieve.slabRoots.push(root>>_sieveBits,root,_getPrime(i));
				}
			}
		}
		const uint64_t begin=sieveIteration*_sieveSize,end=begin+_sieveSize;
		uint64_t visits=0;
		const bool done=sieve.slabRoots.drain(sieveIteration,[&](uint32_t position,uint32_t prime){
			if((visits++&4095)==0 && !__atomic_load_n(&_works[workIndex].current,__ATOMIC_ACQUIRE))return false;
			uint64_t root=position;
			if(root<begin)throw std::runtime_error("Sparse slab event behind current segment");
			while(root<end){_addToSieveCache(sieve.factorsTable,sieveCache,sieveCachePos,root-begin);root+=prime;}
			if(root<_factorMax)sieve.slabRoots.push(root>>_sieveBits,root,prime);
			return true;
		});
		if(!done)goto sieveEnd;
		if(sieveIteration==_sieveIterations-1){
			std::lock_guard<std::mutex> lock(HorizonNative::mutex);
			HorizonNative::write("\"phase\":\"sieve_slab_memory\",\"reserved_bytes\":"+std::to_string(sieve.slabRoots.bytes())+
			 ",\"slab_reuses\":"+std::to_string(sieve.slabRoots.reuseCount()));
		}
	}
	else if(_sparsePrimeIndex<_primesIndexThreshold){
		if(sieveIteration==0){
			for(auto& bucket:sieve.sparseRoots)bucket.clear();
			for(uint64_t i=_sparsePrimeIndex;i<_primesIndexThreshold;++i){
				if((i&4095)==0 && !__atomic_load_n(&_works[workIndex].current,__ATOMIC_ACQUIRE))goto sieveEnd;
				for(uint64_t f=0;f<_pattern.size();++f){
					const uint32_t key=static_cast<uint32_t>(i*_pattern.size()+f);
					const uint64_t root=sieve.factorsToEliminate[key];
					if(root<_factorMax){
						auto& due=sieve.sparseRoots[root>>_sieveBits];
						due.push_back(static_cast<uint32_t>(root));
						due.push_back(static_cast<uint32_t>(_getPrime(i)));
					}
				}
			}
		}
		const uint64_t begin=sieveIteration*_sieveSize,end=begin+_sieveSize;
		auto& bucket=sieve.sparseRoots[sieveIteration];
		for(size_t event=0;event<bucket.size();event+=2){
			if((event&4095)==0 && !__atomic_load_n(&_works[workIndex].current,__ATOMIC_ACQUIRE))goto sieveEnd;
			// A hit needs only its position and step, not an indirect root identity.
			// This removes a division and scattered root-table load/store per event.
			uint64_t root=bucket[event];const uint64_t prime=bucket[event+1];
			if(root<begin)throw std::runtime_error("Sparse sieve event behind current segment");
			while(root<end){_addToSieveCache(sieve.factorsTable,sieveCache,sieveCachePos,root-begin);root+=prime;}
			if(root<_factorMax){
				auto& due=sieve.sparseRoots[root>>_sieveBits];
				due.push_back(static_cast<uint32_t>(root));due.push_back(static_cast<uint32_t>(prime));
			}
		}
		// Consumed segment capacity is not live state: retaining every peak
		// grows memory with total hits, rather than outstanding scheduled hits.
		std::vector<uint32_t>().swap(bucket);
	}
	
	// Eliminate the p*i + fp factors (p < factorMax).
	if(!task.sieve.denseReady) {
		// Diagnostic only: split the unchanged dense traversal at p=sieveSize.
		// The bitmap is still populated by every root at the original depth.
		static const bool saturationProbe=[] {
			const char* v=std::getenv("HORIZON_NATIVE_SATURATION_PROBE");
			return v && v[0]=='1' && v[1]=='\0';
		}();
		bool probed=false;
		if(saturationProbe && sieveIteration==0 &&
		   _sparsePrimeIndex==_primesIndexThreshold &&
		   _primesIndexThreshold<=_primes32.size()) {
			const auto found=std::lower_bound(_primes32.begin()+firstPrimeIndex,
				_primes32.begin()+_primesIndexThreshold,static_cast<uint32_t>(_sieveSize));
			const uint64_t split=(uint64_t(found-_primes32.begin()))&~uint64_t(1);
			if(split>firstPrimeIndex && split<_primesIndexThreshold) {
				const auto t0=std::chrono::steady_clock::now();
				_processDenseRange(sieve.factorsTable,sieve.factorsToEliminate,firstPrimeIndex,split);
				const auto t1=std::chrono::steady_clock::now();
				uint64_t activeWords=0,liveBits=0;
				for(uint64_t w=0;w<_sieveWords;++w) {
					const uint64_t live=~sieve.factorsTable[w];
					activeWords+=(live!=0);
					liveBits+=__builtin_popcountll(live);
				}
				const auto t2=std::chrono::steady_clock::now();
				_processDenseRange(sieve.factorsTable,sieve.factorsToEliminate,split,_primesIndexThreshold);
				const auto t3=std::chrono::steady_clock::now();
				const auto ns=[](auto a,auto b){return std::chrono::duration_cast<std::chrono::nanoseconds>(b-a).count();};
				std::lock_guard<std::mutex> guard(HorizonNative::mutex);
				HorizonNative::write("\"phase\":\"sieve_saturation_probe\",\"dense_ns\":"+std::to_string(ns(t0,t1))+
					",\"scan_ns\":"+std::to_string(ns(t1,t2))+
					",\"deep_ns\":"+std::to_string(ns(t2,t3))+
					",\"active_words\":"+std::to_string(activeWords)+
					",\"live_bits\":"+std::to_string(liveBits)+
					",\"total_words\":"+std::to_string(_sieveWords)+
					",\"split_prime_index\":"+std::to_string(split)+
					",\"end_prime_index\":"+std::to_string(_primesIndexThreshold));
				probed=true;
			}
		}
		if(!probed) {
			if(_min5Admission)_processMin5Sieve7(sieve,firstPrimeIndex,_sparsePrimeIndex);
			else _processDenseRange(sieve.factorsTable,sieve.factorsToEliminate,firstPrimeIndex,_sparsePrimeIndex);
		}
	}
	
	if (!__atomic_load_n(&_works[workIndex].current,__ATOMIC_ACQUIRE))
		goto sieveEnd;
	
	// Wait for the presieve tasks that generate the additional factors to finish.
	if (sieveIteration == 0) presieveLock.lock();
	
	// Eliminate these factors.
	for (uint64_t i(0), count(sieve.additionalFactorsToEliminateCounts[sieveIteration]); i < count ; i++)
		_addToSieveCache(sieve.factorsTable, sieveCache, sieveCachePos, sieve.additionalFactorsToEliminate[sieveIteration][i]);
	_endSieveCache(sieve.factorsTable, sieveCache);
	
	if (!__atomic_load_n(&_works[workIndex].current,__ATOMIC_ACQUIRE))
		goto sieveEnd;
	
	checkTask.check.nCandidates = 0;
	if(const char* audit=std::getenv("HORIZON_NATIVE_SIEVE_AUDIT")){
		if(*audit){
			static std::mutex auditLock;std::lock_guard<std::mutex> guard(auditLock);
			std::ofstream out(audit,std::ios::app);
			const bool tiles=std::getenv("HORIZON_NATIVE_SIEVE_AUDIT_TILES") && std::string(std::getenv("HORIZON_NATIVE_SIEVE_AUDIT_TILES"))=="1";
			if(tiles) {
				for(unsigned part=0;part<4;++part) {
					const auto digest=sha256(reinterpret_cast<const uint8_t*>(sieve.factorsTable+part*(_sieveWords/4)),uint32_t(_sieveWords*2));
					out<<_works[workIndex].job.id<<":"<<sieve.id<<":"<<sieveIteration<<":"<<part<<":"<<v8ToHexStr(a8ToV8(digest))<<"\n";
				}
			} else {
				const auto digest=sha256(reinterpret_cast<const uint8_t*>(sieve.factorsTable),static_cast<uint32_t>(_sieveWords*8));
				out<<_works[workIndex].job.id<<":"<<sieve.id<<":"<<sieveIteration<<":"<<v8ToHexStr(a8ToV8(digest))<<"\n";
				// Closed-fixture only: certify every affine root transition too,
				// including the last iteration where a bitmap alone is insufficient.
				if(_affineRoots && std::getenv("HORIZON_NATIVE_SIEVE_ROOT_AUDIT") &&
				   std::string(std::getenv("HORIZON_NATIVE_SIEVE_ROOT_AUDIT"))=="1") {
					const auto rootsDigest=sha256(reinterpret_cast<const uint8_t*>(sieve.factorsToEliminate),static_cast<uint32_t>(_primesIndexThreshold*4));
					out<<_works[workIndex].job.id<<":"<<sieve.id<<":"<<sieveIteration<<":roots:"<<v8ToHexStr(a8ToV8(rootsDigest))<<"\n";
				}
			}
		}
	}
	checkTask.check.offsetId = sieve.id;
	checkTask.check.factorStart = sieveIteration*_sieveSize;
	if(_compactSegments) {
		if(sieveIteration==0 || sieve.pendingWork!=workIndex)sieve.pendingCount=0;
		sieve.pendingWork=workIndex;
		checkTask.check.factorStart=0;
		checkTask.check.nCandidates=sieve.pendingCount;
		std::copy_n(sieve.pendingFactors.begin(),sieve.pendingCount,checkTask.check.factorOffsets.begin());
	}
	// Extract candidates from the sieve and create verify tasks of up to maxCandidatesPerCheckTask candidates.
	for (uint32_t b(0) ; b < _sieveWords ; b++) {
		uint64_t sieveWord(~sieve.factorsTable[b]); // ~ is the Bitwise Not: ones then indicate the candidates and zeros the previously eliminated numbers.
		while (sieveWord != 0) {
			const uint32_t nEliminatedUntilNext(__builtin_ctzll(sieveWord)), candidateIndex((b*64) + nEliminatedUntilNext); // __builtin_ctzll returns the number of leading 0s.
			checkTask.check.factorOffsets[checkTask.check.nCandidates] = _compactSegments?
				static_cast<uint32_t>(sieveIteration*_sieveSize+candidateIndex):candidateIndex;
			if(_min5Admission){
				const std::array<const uint64_t*,5> bad{sieve.optionalCompositePlanes[0].data(),sieve.optionalCompositePlanes[1].data(),
					sieve.optionalCompositePlanes[2].data(),sieve.optionalCompositePlanes[3].data(),sieve.optionalCompositePlanes[4].data()};
				const uint8_t certificate=nativeMin5Certificate(bad,candidateIndex);
				checkTask.check.factorOffsets[checkTask.check.nCandidates]=nativeMin5Pack(candidateIndex,certificate);
				++packetClasses[HorizonNative::min5ClassIndex(certificate)];
			}
			checkTask.check.nCandidates++;
			if (checkTask.check.nCandidates == maxCandidatesPerCheckTask) {
				if (!__atomic_load_n(&_works[workIndex].current,__ATOMIC_ACQUIRE))
					goto sieveEnd;
				_works[workIndex].nRemainingCheckTasks++;
				_tasks.push_back(checkTask);
				if(_min5Admission){HorizonNative::publishedMin5(packetClasses,true);packetClasses.fill(0);}
				checkTask.check.nCandidates = 0;
			}
			sieveWord &= sieveWord - 1; // Change the candidate's bit from 1 to 0.
		}
	}
	if (!__atomic_load_n(&_works[workIndex].current,__ATOMIC_ACQUIRE))
		goto sieveEnd;
	if(_compactSegments && sieveIteration+1<_sieveIterations) {
		sieve.pendingCount=checkTask.check.nCandidates;
		std::copy_n(checkTask.check.factorOffsets.begin(),sieve.pendingCount,sieve.pendingFactors.begin());
	}
	else if (checkTask.check.nCandidates > 0) {
		_works[workIndex].nRemainingCheckTasks++;
		_tasks.push_back(checkTask);
		if(_min5Admission)HorizonNative::publishedMin5(packetClasses);
	}
	if (sieveIteration + 1 < _sieveIterations) {
		if (_threads > 1)
			_tasks.push_front(Task::SieveTask(workIndex, sieve.id, sieveIteration + 1));
		else // Allow mining with 1 Thread without having to wait for all the blocks to be processed.
			_tasks.push_back(Task::SieveTask(workIndex, sieve.id, sieveIteration + 1));
		return; // Sieving still not finished, do not go to sieveEnd.
	}
sieveEnd:
	sieve.pendingCount=0;sieve.pendingWork=nWorks;
	_tasksDoneInfos.push_back(TaskDoneInfo{Task::Type::Sieve, {}});
}

// Riecoin uses GMP's mpz_probab_prime_p for the PoW, but the Fermat Test is significantly faster and more suitable for the miner.
// n is probably prime if a^(n - 1) ≡ 1 (mod n) for one 0 < a < p or more.
static const mpz_class mpz2(2); // Here, we test with one a = 2.
bool isPrimeFermat(const mpz_class& n) {
	mpz_class r, nm1(n - 1);
	mpz_powm(r.get_mpz_t(), mpz2.get_mpz_t(), nm1.get_mpz_t(), n.get_mpz_t()); // r = 2^(n - 1) % n
	return r == 1;
}

#if defined(__SSE2__) || defined(HORIZON_EXTERNAL_IFMA)
bool Instance::_testPrimesIspc(const std::array<uint32_t, maxCandidatesPerCheckTask> &factorOffsets, uint32_t is_prime[maxCandidatesPerCheckTask], const mpz_class &candidateStart, mpz_class &candidate, uint32_t count) { // Assembly optimized prime testing by Michael Bell
	HorizonNative::Scope q0Profile(3);
	if(!workerCpuFeatures.avx2 && !(HorizonNative::ifma && HorizonNative::ifmaAvailable.load() && workerCpuFeatures.ifma))return false;
	uint32_t M[maxCandidatesPerCheckTask*MAX_N_SIZE], bits(0), N_Size;
	uint32_t *mp(&M[0]);
	for (uint32_t i(0) ; i < count ; i++) {
		candidate = candidateStart + _primorial*factorOffsets[i];
		if (bits == 0) {
			bits = mpz_sizeinbase(candidate.get_mpz_t(), 2);
			N_Size = (bits >> 5) + ((bits & 0x1f) > 0);
			if (N_Size > MAX_N_SIZE) return false;
		}
		else assert(bits == mpz_sizeinbase(candidate.get_mpz_t(), 2));
		memcpy(mp, candidate.get_mpz_t()->_mp_d, N_Size*4);
		mp += N_Size;
	}
	HorizonNative::bits.store(bits);
	HorizonNative::primeIndex.store(static_cast<unsigned>(_primorialNumber));
	if(HorizonNative::ifma && HorizonNative::ifmaAvailable.load() && workerCpuFeatures.ifma && riecoin_ifma52::test(N_Size,count,M,is_prime)) {
#ifdef HORIZON_EXTERNAL_IFMA
		if(count>=8)HorizonNative::pairedAudit(N_Size,M,is_prime,horizon_ifma_sample);
#endif
		return true;
	}
	if(count!=maxCandidatesPerCheckTask || !workerCpuFeatures.avx2)return false; // legacy assembly contract + OS admission
	fermatTest(N_Size, maxCandidatesPerCheckTask, M, is_prime, workerCpuFeatures.avx512);
	return true;
}
#endif

void Instance::_doCheckTask(Task task) {
	if(_min5Admission)_doCheckTaskMin5(task);
	else _doCheckTaskImpl<false>(task,nullptr);
}

__attribute__((noinline)) void Instance::_doCheckTaskMin5(Task& task) {
	std::array<uint8_t,maxCandidatesPerCheckTask> certificates{};
	for(uint32_t i=0;i<task.check.nCandidates;++i){
		certificates[i]=nativeMin5Unpack(task.check.factorOffsets[i]);
		if(task.check.factorOffsets[i]>=_sieveSize)throw std::runtime_error("Min5 local factor outside segment");
	}
	_doCheckTaskImpl<true>(task,certificates.data());
}

template<bool Certified> void Instance::_doCheckTaskImpl(Task& task,uint8_t* certificates) {
	const uint16_t workIndex(task.workIndex);
	HorizonNative::Min5ClassDelta classDelta{};
	// The original input histogram must precede Q0 compaction and the stale guard.
	// Decoded factor words no longer contain certificate bits.
	if constexpr(Certified)classDelta.recordInput(certificates,task.check.nCandidates,maxCandidatesPerCheckTask);
	if (!__atomic_load_n(&_works[workIndex].current,__ATOMIC_ACQUIRE)) {
		if constexpr(Certified){classDelta.obsoleteEntryTasks=1;HorizonNative::complete(0,0,{},{},{},&classDelta);}
		return;
	}
	std::vector<uint64_t> tupleCounts(_pattern.size() + 1, 0);
	std::array<std::uint64_t,6> physicalTested{},physicalPassed{},certifiedComposite{};
	mpz_class candidateStart, candidate;
	mpz_mul_ui(candidateStart.get_mpz_t(), _primorial.get_mpz_t(), task.check.factorStart);
	candidateStart += _works[workIndex].primorialMultipleStart;
	candidateStart += _primorialOffsets[task.check.offsetId];
	
	bool firstTestDone(false);
#if defined(__SSE2__) || defined(HORIZON_EXTERNAL_IFMA)
	if (task.check.nCandidates == maxCandidatesPerCheckTask || (HorizonNative::ifma && task.check.nCandidates>0)) {
		const uint32_t inputCount=task.check.nCandidates;
		uint32_t isPrime[maxCandidatesPerCheckTask];
		if constexpr(Certified)++classDelta.batchAttempts;
		firstTestDone = _testPrimesIspc(task.check.factorOffsets, isPrime, candidateStart, candidate,inputCount);
		if (firstTestDone) {
			if constexpr(Certified)classDelta.recordBatchDone();
			tupleCounts[0] += inputCount;
			task.check.nCandidates = 0;
			for (uint32_t i(0) ; i < inputCount ; i++) {
				if (isPrime[i]) {
					if constexpr(Certified){
						++classDelta.q0Passed[HorizonNative::min5ClassIndex(certificates[i])];
						nativeMin5CompactCertificate(certificates,task.check.nCandidates,i);
					}
					task.check.factorOffsets[task.check.nCandidates++] = task.check.factorOffsets[i];
					tupleCounts[1]++;
				}
			}
		}
	}
#endif
	HorizonNative::Scope remainingProfile(4);
	// Batch the compacted Q0 survivors before walking the remaining tuple.
	// This preserves every candidate and the original mandatory-member rules.
	std::array<uint32_t,maxCandidatesPerCheckTask> q1Result{};
	bool q1Batched=false;
#if defined(__SSE2__) || defined(HORIZON_EXTERNAL_IFMA)
	if(firstTestDone && HorizonNative::ifma && HorizonNative::ifmaAvailable.load() && workerCpuFeatures.ifma && task.check.nCandidates>=4 && _pattern.size()>1){
		std::vector<uint32_t> packed;unsigned words=0;bool sameWidth=true;
		for(uint32_t lane=0;lane<task.check.nCandidates;++lane){
			mpz_class n=candidateStart+_primorial*task.check.factorOffsets[lane];
			n+=mpz_class(std::to_string(_pattern[1]));
			const unsigned width=(mpz_sizeinbase(n.get_mpz_t(),2)+31)/32;
			if(!words){words=width;packed.resize(static_cast<size_t>(words)*task.check.nCandidates);}
			if(width!=words){sameWidth=false;break;}
			memcpy(packed.data()+static_cast<size_t>(lane)*words,n.get_mpz_t()->_mp_d,words*4);
		}
		if(sameWidth)q1Batched=riecoin_ifma52::test(words,task.check.nCandidates,packed.data(),q1Result.data());
		if(q1Batched){
			// The batch executed all lanes, even if a later stale-work guard
			// prevents their consumption. Do not count them again in the tail.
			physicalTested[0]+=task.check.nCandidates;
			for(uint32_t lane=0;lane<task.check.nCandidates;++lane)
				physicalPassed[0]+=q1Result[lane]!=0;
		}
	}
#endif
	
	for (uint32_t i(0) ; i < task.check.nCandidates ; i++) {
		if (!__atomic_load_n(&_works[workIndex].current,__ATOMIC_ACQUIRE)) break;
		candidate = candidateStart + _primorial*task.check.factorOffsets[i];
		
		// A completed batch already tested and counted Q0, including on POSIX
		// builds with external IFMA and no __SSE2__ macro. Only a failed or
		// unavailable batch may enter the scalar fallback.
		if (!firstTestDone) {
			tupleCounts[0]++;
			const bool q0Prime=isPrimeFermat(candidate);
			if constexpr(Certified)classDelta.recordScalarQ0(certificates[i],q0Prime);
			if (!q0Prime) continue;
			tupleCounts[1]++;
		}
		
		const uint32_t survivorLane=i;
		unsigned certificateClass=0;
		if constexpr(Certified){certificateClass=HorizonNative::min5ClassIndex(certificates[survivorLane]);++classDelta.tailStarted[certificateClass];}
		uint32_t primeCount(1), offsetSum(0);
		// Test primality of the other elements of the tuple if candidate + 0 is prime.
		for (std::vector<uint64_t>::size_type i(1) ; i < _pattern.size() ; i++) {
			offsetSum += _pattern[i];
			mpz_add_ui(candidate.get_mpz_t(), candidate.get_mpz_t(), _pattern[i]);
			bool knownComposite=false;
			if constexpr(Certified)knownComposite=(certificates[survivorLane]&(1U<<i))!=0;
			if(i<=6){if(knownComposite)++certifiedComposite[i-1];else if(!(i==1 && q1Batched))++physicalTested[i-1];}
			if (!knownComposite && ((i==1 && q1Batched) ? q1Result[survivorLane]!=0 : isPrimeFermat(mpz_class(candidate)))) {
				if(i<=6 && !(i==1 && q1Batched))++physicalPassed[i-1];
				primeCount++;
				tupleCounts[primeCount]++;
			}
			else if (!_patternMin[i]) {
				int candidatesRemaining(_primeCountTarget - 1 - i);
				if constexpr(Certified) {
					// Future exact-composite certificates are not possible primes.
					// Stop as soon as min5 is unreachable, not when their turn arrives.
					const unsigned futureMask=0x7fU & ~((1U<<(i+1))-1U);
					candidatesRemaining-=__builtin_popcount(unsigned(certificates[survivorLane])&futureMask);
				}
				if ((primeCount + candidatesRemaining) < _primeCountMin) break; // No chance to met the requirement anymore.
			}
			else break;
		}
		// Submit if requirements satisfied (and Job still valid).
		if constexpr(Certified)if(primeCount>=_primeCountMin)++classDelta.fermatMin5[certificateClass];
		if (__atomic_load_n(&_works[workIndex].current,__ATOMIC_ACQUIRE) && primeCount >= _primeCountMin) {
			std::string message;
			const mpz_class basePrime(candidate - offsetSum);
			// Full validation only for rare final proofs, never every entering lane.
			mpz_class checked=basePrime;unsigned exactCount=0;bool mandatory=true;
			{ HorizonNative::Scope finalProfile(5);
			for(std::size_t member=0;member<_pattern.size();++member){
				if(member)checked+=mpz_class(std::to_string(_pattern[member]));
				const bool ok=mpz_probab_prime_p(checked.get_mpz_t(),32)!=0;
				exactCount+=ok;mandatory=mandatory&&(!_patternMin[member]||ok);
			}
			}
			const bool stillCurrent=__atomic_load_n(&_works[workIndex].current,__ATOMIC_ACQUIRE);
			if constexpr(Certified){
				++classDelta.gmpChecked[certificateClass];
				const bool valid=mandatory && exactCount>=_primeCountMin;
				classDelta.gmpValid[certificateClass]+=valid;
				classDelta.gmpValidCurrent[certificateClass]+=valid && stillCurrent;
				HorizonNative::finalChecked(_works[workIndex].job.id,basePrime.get_str(16),primeCount,exactCount,mandatory,stillCurrent,
					static_cast<int>(certificateClass),certificates[survivorLane]);
			}
			else HorizonNative::finalChecked(_works[workIndex].job.id,basePrime.get_str(16),primeCount,exactCount,mandatory,stillCurrent);
			// This classification uses the already completed seven-member GMP32
			// audit, not sieve entries or individual member PRP counters.
			const uint64_t proofFactor=uint64_t(task.check.factorStart)+uint64_t(task.check.factorOffsets[i]);
			const auto sciencePattern=DebianScience::incremental_pattern(_pattern);
			const auto science=DebianScience::evaluate(basePrime.get_mpz_t(),exactCount,sciencePattern);
			const Result verified{
				.jobId = _works[workIndex].job.id, .threadId = threadId,
				.result = basePrime, .primeCount = exactCount,
				.primorialNumber = static_cast<uint16_t>(_primorialNumber),
				.primorialFactor = proofFactor,
				.primorialOffset = _primorialOffsetsU64[task.check.offsetId],
				.science = science};
			if(_pattern.size()==7) {
				const auto encoded=nativeNonceV1(verified.primorialNumber,verified.primorialFactor,
					verified.primorialOffset,_works[workIndex].job.difficultyOffset);
				std::ostringstream nonce;nonce<<std::hex<<std::setfill('0');
				for(auto byte=encoded.rbegin();byte!=encoded.rend();++byte)nonce<<std::setw(2)<<unsigned(*byte);
				HorizonNative::tupleVerified(verified.jobId,nonce.str(),exactCount,science,stillCurrent);
			}
			if(!mandatory || exactCount<_primeCountMin || !stillCurrent)continue;
			primeCount=exactCount;
			if(_experimentalPrimorial32)
				NativeExperimentalPrimorial::proof(basePrime,_works[workIndex].primorialMultipleStart,_primorial,_primorialOffsetsU64[task.check.offsetId],proofFactor,_factorMax);
			_addResult(verified);
			if constexpr(Certified)++classDelta.resultEnqueued[certificateClass];
		}
	}
	std::lock_guard<std::mutex> lock(_countsLock);
	if constexpr(Certified)HorizonNative::complete(tupleCounts[0],tupleCounts[1],physicalTested,physicalPassed,certifiedComposite,&classDelta,&tupleCounts);
	else HorizonNative::complete(tupleCounts[0],tupleCounts[1],physicalTested,physicalPassed,certifiedComposite,nullptr,&tupleCounts);
	if (_tupleCounts.size() == tupleCounts.size()) // Do not update if Tuple Length changed meanwhile (in case of a Fork, or can be observed with the Test Server).
		std::transform(_tupleCounts.begin(), _tupleCounts.end(), tupleCounts.begin(), _tupleCounts.begin(), std::plus<uint64_t>());
}

void Instance::_doTasks(const uint16_t id) { // Worker Threads run here until the miner is stopped
	// Thread initialization.
	threadId = id;
	NativeTraceRuntime::bind(GetCurrentThreadId());
	factorsCache = new uint64_t*[_sieveWorkers];
	factorsCacheCounts = new uint64_t*[_sieveWorkers];
	for (int i(0) ; i < _sieveWorkers ; i++) {
		factorsCache[i] = new uint64_t[factorsCacheSize];
		factorsCacheCounts[i] = new uint64_t[_sieveIterations];
		for (uint64_t j(0) ; j < _sieveIterations ; j++)
			factorsCacheCounts[i][j] = 0;
	}
	// Threads are fetching tasks from the queues. The first part of the constellation search is sieving to generate candidates, which is done by the Presieve and Sieve tasks.
	// Once the candidates were generated, they are tested whether they are indeed base primes of constellations using the Fermat Test.
	while (_running) {
		Task task;
		bool trackedTask(false);
		bool trackedAssist(false);
		bool received(true);
		{ NativeTraceRuntime::Span budgetWait(6);
		if (!_threadBudget.enter(id)) break;
		}
		{ HorizonNative::Scope waitProfile(0);
		if (!_presieveTasks.try_pop_front(task)) { // Presieve Tasks have priority
			const auto mayTake=[this,id]{return _threadBudget.mayTakeTask(id);};
			bool ignoredAssist=false;
			if(_assistSieve) {
				if(_assistFusedQueue) {received=_tasks.blocking_pop_front_tracked(task,trackedAssist,mayTake);trackedTask=received;}
				else if(_tasks.try_pop_front_tracked(task))trackedTask=true;
				else if(_sieveAssistTasks.try_pop_front_tracked(task))trackedAssist=true;
				else {received=_tasks.blocking_pop_front_tracked(task,ignoredAssist,mayTake);trackedTask=received;}
			} else {
				received=_tasks.blocking_pop_front_tracked(task,ignoredAssist,mayTake);
				trackedTask=received;
			}
		}
		}
		if(!received){_threadBudget.leave(id);continue;}
		NativeTraceRuntime::setContext(task.workIndex);
		NativeTraceRuntime::event(10,0,static_cast<unsigned>(task.type));
		if (task.type == Task::Type::Presieve) {
			HorizonNative::Scope presieveProfile(1);
			_doPresieveTask(task);
			_tasksDoneInfos.push_back(TaskDoneInfo{Task::Type::Presieve, {task.presieve.start}});
		}
		if (task.type == Task::Type::Sieve) {
			HorizonNative::Scope sieveProfile(2);
			_doSieveTask(task);
			// The Sieve's Task Done Info is created in _doSieveTask
		}
		if(task.type==Task::Type::SievePart) {
			HorizonNative::Scope sieveProfile(2);
			_doSievePartTask(task,trackedAssist);
		}
		if (task.type == Task::Type::Check) {
			_doCheckTask(task);
			// The completing worker retires ownership before waking the manager.
			// This removes the split counter/receipt bookkeeping race across jobs.
			_works[task.workIndex].nRemainingCheckTasks--;
			_tasksDoneInfos.push_back(TaskDoneInfo{Task::Type::Check, {task.workIndex}});
		}
		if (trackedTask)
			_tasks.retire_tracked();
		if (trackedAssist && !_assistFusedQueue)
			_sieveAssistTasks.retire_tracked();
		_threadBudget.leave(id);
		NativeTraceRuntime::event(10,1,static_cast<unsigned>(task.type));
	}
	// Thread clean up.
	for (int i(0) ; i < _sieveWorkers ; i++) {
		delete[] factorsCacheCounts[i];
		delete[] factorsCache[i];
	}
	delete[] factorsCacheCounts;
	delete[] factorsCache;
}

void Instance::invalidateWork() {
	for (auto &work : _works)
		__atomic_store_n(&work.current,false,__ATOMIC_RELEASE);
}

void Instance::_manageTasks() {
	NativeTraceRuntime::bind(GetCurrentThreadId());
	Stella::Job job;
	_currentWorkIndex = 0;
	bool waitingForJob=false;
	while (_running) {
		// Pop next Job, wait if there is none.
		if (!_availableJobs.try_pop_front(job)) {
			if(!waitingForJob){NativeTraceRuntime::event(7,0);waitingForJob=true;}
			if (_fixedDomainDrainRequested.load(std::memory_order_acquire)) {
				// Every Sieve producer has finished before the manager reaches this
				// branch, so no future task can be published.  Queue emptiness plus the
				// lock-coupled in-flight count is therefore an exact terminal receipt.
				while (_running && (!_tasks.tracked_drained() || !_sieveAssistTasks.tracked_drained()))
					std::this_thread::sleep_for(1ms);
				if (!_running) {NativeTraceRuntime::event(7,1);return;}
				_fixedDomainDrained.store(true, std::memory_order_release);
				while (_running) std::this_thread::sleep_for(2ms);
				NativeTraceRuntime::event(7,1);return;
			}
			std::this_thread::sleep_for(2ms);
			continue;
		}
		
		if(waitingForJob){NativeTraceRuntime::event(7,1);waitingForJob=false;}
		NativeTraceRuntime::setContext(_currentWorkIndex);
		NativeTraceRuntime::event(8,0);
		_works[_currentWorkIndex].job = job;
		// Announce before admission/worker activation; science counters begin at
		// known zero only for this actually published, instrumented work.
		HorizonNative::scienceCoverage(job.id,_pattern.size()==7,
			DebianScience::incremental_pattern(_pattern).supported);
		if (job.clearPreviousJobs)
			invalidateWork();
		if(_experimentalPrimorial32)
			_works[_currentWorkIndex].primorialMultipleStart=NativeExperimentalPrimorial::workBase(job.target,_primorial,_factorMax,_primorialOffsetsU64,_patternCumulative.back(),_experimentalOffsetWindowBits);
		else
			_works[_currentWorkIndex].primorialMultipleStart = _works[_currentWorkIndex].job.target + _primorial - (_works[_currentWorkIndex].job.target % _primorial);
		if(_min5Admission && (_primorialOffsets.empty() ||
		   _works[_currentWorkIndex].primorialMultipleStart+*std::min_element(_primorialOffsets.begin(),_primorialOffsets.end())<=u64ToMpz(_getPrime(_nPrimes-1))))
			throw std::runtime_error("Min5 composite certificates require all candidates greater than the largest sieve prime");
		__atomic_store_n(&_works[_currentWorkIndex].current,true,__ATOMIC_RELEASE);
		
		// Reset Stats and Sieve State.
		// Phase accounting lives in HorizonNative's atomics. Legacy duration
		// fields are ABI padding only: shared worker writes were data races.
		for (auto &sieve : _sieves) {
			for (uint64_t j(0) ; j < _sieveIterations ; j++)
				sieve.additionalFactorsToEliminateCounts[j] = 0;
		}
		NativeTraceRuntime::event(8,1);
		// Create Presieve Tasks.
		uint64_t nPresieveTasks(_threads*8ULL);
		int32_t nRemainingNormalPresieveTasks(0), nRemainingAdditionalPresieveTasks(0);
		const uint32_t remainingTasks(_tasks.size());
		const uint64_t primesPerPresieveTask((_nPrimes - _primorialNumber)/nPresieveTasks + 1ULL);
		for (uint64_t start(_primorialNumber) ; start < _nPrimes ; start += primesPerPresieveTask) {
			const uint64_t end(std::min(_nPrimes, start + primesPerPresieveTask));
			_presieveTasks.push_back(Task::PresieveTask(_currentWorkIndex, start, end));
			_tasks.push_front(Task{Task::Type::Dummy, _currentWorkIndex, {}}); // Ensure a thread wakes up to grab the mod work.
			if (start < _primesIndexThreshold) nRemainingNormalPresieveTasks++;
			else nRemainingAdditionalPresieveTasks++;
		}
		
		// Sieve Tasks cannot be started until all Presieve Tasks are finished.
		while (nRemainingNormalPresieveTasks > 0) {
			const TaskDoneInfo taskDoneInfo(_tasksDoneInfos.blocking_pop_front());
			if (!_running) return; // Can happen if stopThreads is called while this Thread is stuck in this blocking_pop_front().
			if (taskDoneInfo.type == Task::Type::Presieve) {
				if (taskDoneInfo.firstPrimeIndex < _primesIndexThreshold) nRemainingNormalPresieveTasks--;
				else nRemainingAdditionalPresieveTasks--;
			}
			else if (taskDoneInfo.type == Task::Type::Check) {}
			else assert(false); // Unexpected Sieve Task done during Presieving. Should never happen but useful for debugging if trying to improve the Job Management.
		}
		assert(_works[_currentWorkIndex].nRemainingCheckTasks == 0);
		
		// Create Sieve Tasks
		for (std::vector<Sieve>::size_type i(0) ; i < _sieves.size() ; i++) {
			_sieves[i].presieveLock.lock();
			_tasks.push_front(Task::SieveTask(_currentWorkIndex, i, 0));
		}
		
		int nRemainingSieves(_sieveWorkers);
		while (nRemainingAdditionalPresieveTasks > 0) {
			const TaskDoneInfo taskDoneInfo(_tasksDoneInfos.blocking_pop_front());
			if (!_running) {
				for (auto &sieve : _sieves) sieve.presieveLock.unlock();
				return;
			}
			if (taskDoneInfo.type == Task::Type::Presieve) nRemainingAdditionalPresieveTasks--;
			else if (taskDoneInfo.type == Task::Type::Sieve) nRemainingSieves--;
			else if (taskDoneInfo.type == Task::Type::Check) {}
			else assert(false);
		}
		for (auto &sieve : _sieves) sieve.presieveLock.unlock();
		
		// Measure how low the number of pending Tasks have been and later adjust the Remaining Tasks Target in function of this.
		uint32_t nRemainingTasksMin(std::min(remainingTasks, _tasks.size()));
		while (nRemainingSieves > 0) {
			const TaskDoneInfo taskDoneInfo(_tasksDoneInfos.blocking_pop_front());
			if (!_running) return;
			if (taskDoneInfo.type == Task::Type::Sieve) nRemainingSieves--;
			else if (taskDoneInfo.type == Task::Type::Check) {}
			else assert(false); // Unexpected Presieve Task done during Sieving. Should never happen but useful for debugging if trying to improve the Job Management.
			nRemainingTasksMin = std::min(nRemainingTasksMin, _tasks.size());
		}
		
		// Adjust the Remaining Tasks Target.
		if (__atomic_load_n(&_works[_currentWorkIndex].current,__ATOMIC_ACQUIRE) && !job.clearPreviousJobs) {
			// std::cout << "Min work outstanding during sieving: "s << nRemainingTasksMin << "\n"s;
			if (remainingTasks > _nRemainingCheckTasksTarget - _threads*2) {
				// If we are acheiving our work target, then adjust it towards the amount required to maintain a healthy minimum work queue length.
				if (nRemainingTasksMin == 0) // Need more, but don't know how much, try adding some.
					_nRemainingCheckTasksTarget += 4*_threads*_sieveWorkers;
				else { // Adjust towards target of min work = 4*threads.
					const uint32_t targetMaxWork((_nRemainingCheckTasksTarget - nRemainingTasksMin) + 8*_threads);
					_nRemainingCheckTasksTarget = (_nRemainingCheckTasksTarget + targetMaxWork)/2;
				}
			}
			else if (nRemainingTasksMin > 4u*_threads) { // Didn't make the target, but also didn't run out of work. Can still adjust target.
				const uint32_t targetMaxWork((remainingTasks - nRemainingTasksMin) + 10*_threads);
				_nRemainingCheckTasksTarget = (_nRemainingCheckTasksTarget + targetMaxWork)/2;
			}
			// Else not enough Check Tasks are produced and the CPU is possibly going to be underused. User can alleviate this by increasing the SieveWorkers, but no adjustment of the Target here would help. The Job management needs to be improved as a whole to fix the underlying issue for good.
			_nRemainingCheckTasksTarget = std::min(_nRemainingCheckTasksTarget, _tasksDoneInfos.size() - 9*_threads);
			// std::cout << "Work target before starting next block now: "s << _nRemainingCheckTasksTarget << "\n"s;
		}
		
		// Remove surplus Check Tasks in accordance with the Target.
		while (_works[_currentWorkIndex].nRemainingCheckTasks > _nRemainingCheckTasksTarget) {
			const TaskDoneInfo taskDoneInfo(_tasksDoneInfos.blocking_pop_front());
			if (!_running) return;
			if (taskDoneInfo.type != Task::Type::Check)
				assert(false); // Only Check Tasks are expected here. Should never happen but useful for debugging if trying to improve the Job Management.
		}
		
		// Before starting next Job, ensure that any Check Tasks left of its work slot are finished.
		_currentWorkIndex = (_currentWorkIndex + 1) % nWorks;
		while (_works[_currentWorkIndex].nRemainingCheckTasks > 0) {
			const TaskDoneInfo taskDoneInfo(_tasksDoneInfos.blocking_pop_front());
			if (!_running) return;
			if (taskDoneInfo.type != Task::Type::Check)
				assert(false); // Only Check Tasks are expected here. Should never happen but useful for debugging if trying to improve the Job Management.
		}
		// std::cout << "Job Timing: "s << _presieveTime.count() << "/"s << _sieveTime.count() << "/"s << _verifyTime.count() << ", tasks: "s << _works[0].nRemainingCheckTasks << ", "s << _works[1].nRemainingCheckTasks << "\n"s;
	}
}

bool Instance::hasAcceptedPatterns(const std::vector<std::vector<uint64_t>> &acceptedPatterns) const {
	for (const auto &acceptedPattern : acceptedPatterns) {
		bool compatible(true);
		for (uint16_t i(0) ; i < acceptedPattern.size() ; i++) {
			if (i >= _pattern.size() ? true : acceptedPattern[i] != _pattern[i]) {
				compatible = false;
				break;
			}
		}
		if (compatible)
			return true;
	}
	return false;
}

std::string doubleToString(const double d, const uint16_t precision) {
	std::ostringstream oss;
	if (precision == 0)
		oss << d;
	else
		oss << FIXED(precision) << d;
	return oss.str();
}

std::string formattedCounts(const std::vector<uint64_t> &counts, const uint64_t m) {
	std::ostringstream oss;
	oss << "(";
	for (uint64_t i(m) ; i < counts.size() ; i++) {
		oss << counts[i];
		if (i != counts.size() - 1) oss << " ";
	}
	oss << ")";
	return oss.str();
}

std::string formattedTime(const double &time) {
	std::ostringstream oss;
	const uint32_t timeInt(time*1000.);
	oss << "[" << timeInt/86400000 << ":" << leading0s(2) << (timeInt/3600000) % 24 << ":" << leading0s(2) << (timeInt/60000) % 60 << ":" << leading0s(2) << (timeInt/1000) % 60 << "." << (timeInt/100) % 10 << "]";
	return oss.str();
}
std::string formattedClockTimeNow() {
	const auto now(std::chrono::system_clock::now());
	const auto seconds(std::chrono::time_point_cast<std::chrono::seconds>(now));
	const auto milliseconds(std::chrono::duration_cast<std::chrono::milliseconds>(now - seconds));
	const std::time_t timeT(std::chrono::system_clock::to_time_t(now));
	const std::tm *timeTm(std::gmtime(&timeT));
	std::ostringstream oss;
	oss << "[" << std::put_time(timeTm, "%b %d %H:%M:%S") << "." << static_cast<uint32_t>(std::floor(milliseconds.count()))/100 << "]";
	return oss.str();
}
std::string formattedDuration(const double &duration) {
	std::ostringstream oss;
	if (duration < 0.001) oss << std::round(1000000.*duration) << " us";
	else if (duration < 1.) oss << std::round(1000.*duration) << " ms";
	else if (duration < 60.) oss << FIXED(2 + (duration < 10.)) << duration << " s";
	else if (duration < 3600.) oss << FIXED(2 + (duration/60. < 10.)) << duration/60. << " min";
	else if (duration < 86400.) oss << FIXED(2 + (duration/3600. < 10.)) << duration/3600. << " h";
	else if (duration < 31556952.) oss << FIXED(3) << duration/86400. << " d";
	else oss << FIXED(3) << duration/31556952. << " y";
	return oss.str();
}

}
