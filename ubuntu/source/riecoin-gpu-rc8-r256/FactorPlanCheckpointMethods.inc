// Included inside FactorPlan's public section. No accepted GPU state is saved.
 riecoin_r215::Contract checkpoint_contract(riecoin_r215::Contract c)const{
  need(sealed_&&!records_.empty());c.begin=records_.front().snapshot.tag().begin;c.end=next_input_;c.rows=rows_;
  need(riecoin_r215::valid_contract(c));return c;
 }
 std::vector<u64> checkpoint_factors()const{
  need(sealed_);std::vector<u64> factors;factors.reserve(std::size_t(rows_));
  for(const auto& r:records_)r.snapshot.append_factors(factors);need(factors.size()==rows_);return factors;
 }
 bool checkpoint_full_cohort(const std::filesystem::path& path,riecoin_r215::Contract c)const{
  c=checkpoint_contract(c);need(std::filesystem::is_regular_file(path));
  need(std::filesystem::file_size(path)<=riecoin_r215::max_file_bytes);
  std::ifstream input(path,std::ios::binary);need(bool(input));const auto h=riecoin_r215::read_header(input,c);
  need(std::filesystem::file_size(path)==riecoin_r215::wire_bytes(h.contract.rows,h.records));
  auto factors=checkpoint_factors();input.clear();input.seekg(0);need(bool(input));
  riecoin_r215::read_proposals(input,c,[&](u64 row){return factors[std::size_t(row)];},[](riecoin_r215::Proposal){});
  return h.contract.rows==c.rows&&h.contract.end==c.end;
 }
 void export_checkpoint(const std::filesystem::path& path,riecoin_r215::Contract c)const{
  need(filtered_&&members_mode_&&next_restore_==0);c=checkpoint_contract(c);
  u64 count=0;for(const auto& r:records_)count+=r.member_witnesses.size();need(count==member_proposals_);
  const auto bytes=riecoin_r215::wire_bytes(rows_,count);auto temporary=path;temporary+=".pending";
  need(!std::filesystem::exists(path)&&!std::filesystem::exists(temporary));
  const auto directory=path.has_parent_path()?path.parent_path():std::filesystem::current_path();
  need(std::filesystem::space(directory).available>=bytes+536870912ull);
  std::ofstream output(temporary,std::ios::binary|std::ios::app);need(bool(output)&&output.tellp()==std::streampos(0));
  riecoin_r215::write_header(output,{c,count});
  u64 previous=0,observed=0;
  for(const auto& r:records_){std::vector<u64> factors;r.snapshot.append_factors(factors);
   for(const auto factor:factors){need(factor>=c.begin&&factor<c.end&&(!observed||factor>previous));
    riecoin_r215::put64(output,factor);previous=factor;++observed;}}
  need(observed==rows_);u64 offset=0,written=0;
  for(const auto& r:records_){const auto n=r.snapshot.tag().rows;
   for(const auto w:r.member_witnesses){need(riecoin_r213::valid(w,n)&&offset+w.row<rows_);
    const riecoin_r215::Proposal entry{w.divisor,unsigned(offset+w.row),w.member};
    riecoin_r215::write_proposal(output,entry,c);++written;}
   offset+=n;}
  need(offset==rows_&&written==count);riecoin_r215::write_trailer(output,count);output.flush();need(bool(output));output.close();need(!output.fail());
  need(std::filesystem::file_size(temporary)==bytes);
  // Exclusive atomic publication on the same filesystem; never replace an
  // existing file. Retain the pending name as a second link, not another copy.
  std::filesystem::create_hard_link(temporary,path);need(std::filesystem::file_size(path)==bytes);
  std::cout<<"phase=r215_checkpoint_export rows="<<rows_<<" proposals="<<count<<" bytes="<<bytes
   <<" untrusted_proposals=1 current_N40_reverification_required=1 accepted_verdicts_saved=0 atomic_exclusive_hardlink=1 pending_link_retained=1\n";
 }
 riecoin_r215::MergeResult import_checkpoint(const std::filesystem::path& path,riecoin_r215::Contract c,bool report=true){
  need(filtered_&&members_mode_&&next_restore_==0);c=checkpoint_contract(c);
  need(std::filesystem::is_regular_file(path)&&std::filesystem::file_size(path)<=riecoin_r215::max_file_bytes);
  std::ifstream input(path,std::ios::binary);need(bool(input));const auto h=riecoin_r215::read_header(input,c);
  need(std::filesystem::file_size(path)==riecoin_r215::wire_bytes(h.contract.rows,h.records));
  auto factors=checkpoint_factors();std::vector<riecoin_r215::BankView> views;views.reserve(records_.size());
  for(auto& r:records_)views.push_back({&r.member_witnesses,r.snapshot.tag().rows});
  const u64 entry_budget=(1600000000ull-rows_*8)/sizeof(riecoin_r213::WideWitness);
  const auto result=riecoin_r215::merge_proposals(input,c,factors,views,entry_budget);
  member_proposals_+=result.added;certified_+=result.added_q0;member_discarded_+=result.unknown;
  need(certified_<=rows_);u64 actual=0;for(const auto& r:records_)actual+=r.member_witnesses.size();need(actual==member_proposals_);
  if(report)std::cout<<"phase=r215_checkpoint_import raw="<<result.raw<<" unique_added="<<result.added
   <<" Q0_added="<<result.added_q0<<" duplicate_keys="<<result.duplicates<<" optional_UNKNOWN="<<result.unknown
   <<" saved_rows="<<result.saved_rows<<" full_cohort="<<(result.full_cohort?1:0)
   <<" current_N40_reverification_required=1 accepted_verdicts_loaded=0\n";
  return result;
 }
 void qualification_checkpoint_roundtrip(const std::filesystem::path& path,riecoin_r215::Contract c){
  need(filtered_&&members_mode_&&next_restore_==0&&rows_<=1000000ull);
  const auto expected=member_proposals_,q0=certified_,unknown=member_discarded_;
  export_checkpoint(path,c);std::vector<std::vector<riecoin_r213::WideWitness>> originals;originals.reserve(records_.size());
  for(auto& r:records_){originals.push_back(std::move(r.member_witnesses));r.member_witnesses.clear();}
  member_proposals_=0;certified_=0;
  const auto restored=import_checkpoint(path,c);
  need(restored.added==expected&&restored.added_q0==q0&&restored.full_cohort&&member_discarded_==unknown);
  for(std::size_t i=0;i<records_.size();++i){const auto& actual=records_[i].member_witnesses;need(actual.size()==originals[i].size());
   for(std::size_t j=0;j<actual.size();++j)need(actual[j].divisor==originals[i][j].divisor&&actual[j].row==originals[i][j].row&&actual[j].member==originals[i][j].member);}
  const auto duplicate=import_checkpoint(path,c,false);
  need(!duplicate.added&&duplicate.duplicates==expected&&member_proposals_==expected&&certified_==q0&&member_discarded_==unknown);
  std::cout<<"phase=r215_checkpoint_roundtrip proposals="<<expected<<" restored_unique="<<restored.added
   <<" duplicated_second_import="<<duplicate.duplicates<<" exact_order_and_values=1 Q0_conserved=1 optional_UNKNOWN_conserved=1 current_N40_verifier_still_required=1\n";
 }
