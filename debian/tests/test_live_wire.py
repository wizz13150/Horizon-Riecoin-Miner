"""Real native wire forms and terminal style; no GPU work or connection."""
import importlib.util
import io
from pathlib import Path
import unittest

ROOT=Path(__file__).resolve().parents[1]


def load(name,path):
    spec=importlib.util.spec_from_file_location(name,path)
    module=importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class LiveWire(unittest.TestCase):
    def test_actual_csv_updates_once_and_accumulates_across_jobs(self):
        for engine in ('cpu','gpu'):
            model=load(engine+'_wire',ROOT/'cli'/('riecoin-'+engine)/'console.py').Console()
            model.emit=lambda *args,**kwargs:None
            model.event(dict(phase='work_dispatched',work_id='a'))
            first=dict(phase='q0_measure_progress',work_id='a',
                       tuple_counts='16046417,771750,37231,37038,37038,4167,326,20')
            model.event(first);model.event(first)
            self.assertEqual(model.processing_counts,[16046417,771750,37231,37038,37038,4167,326,20])
            model.event(dict(phase='q0_measure_progress',work_id='a',
                             tuple_counts='16220841,780236,37633,37421,37421,4208,327,20'))
            model.event(first)  # Rewound snapshots cannot subtract counts.
            model.event(dict(phase='work_dispatched',work_id='b'))
            model.event(dict(phase='q0_measure_progress',work_id='b',tuple_counts=[10,9,8,7,6,5,4,3]))
            self.assertEqual(model.processing_counts,[16220851,780245,37641,37428,37427,4213,331,23])
            saved=list(model.processing_counts)
            for invalid in ('1,2,3','-1,2,3,4,5,6,7,8','1,2,3,4,5,6,7,8.0',
                            '1,2,3,4,5,6,7,NaN','[1,2,3,4,5,6,7,8]',[True,2,3,4,5,6,7,8]):
                model.event(dict(phase='q0_measure_progress',work_id='b',tuple_counts=invalid))
            self.assertEqual(model.processing_counts,saved)

    def test_shared_renderer_and_model_are_byte_identical(self):
        for filename in ('console.py','dashboard.py'):
            self.assertEqual((ROOT/'cli/riecoin-cpu'/filename).read_bytes(),
                             (ROOT/'cli/riecoin-gpu'/filename).read_bytes())

    def test_q_classes_from_proofs_not_test_counters_or_shares(self):
        for engine in ('cpu','gpu'):
            model=load(engine+'_proofs',ROOT/'cli'/('riecoin-'+engine)/'console.py').Console()
            model.emit=lambda *args,**kwargs:None
            model.event(dict(phase='work_dispatched',work_id='proof-a'))
            proof=dict(phase='share_proof_admitted',work_id='proof-a',template_id='template-a',
                       nonce_v1_uint256_hex='a'*64,prime_count=5,
                       proof_scope='individual_gmp32_min5_with_holes_not_stage_coverage')
            model.event(proof);model.event(proof)
            self.assertEqual(model.validated_counts,[None]*5+[1,0,0,None,None])
            model.event(dict(phase='share_accepted',prime_count=7))
            model.event(dict(phase='q0_measure_progress',q7_exact=99))
            self.assertEqual(model.validated_counts[7],0)
            extended=dict(proof,nonce_v1_uint256_hex='b'*64,prime_count=7,science_qualified=True,
                          science_scope='gmp64_extended_tuple_not_certificate',science_length=9)
            model.event(extended);model.event(extended)
            self.assertEqual(model.validated_counts,[None]*5+[1,0,1,1,1])
            model.event(dict(proof,nonce_v1_uint256_hex='c'*64,prime_count=7))
            self.assertEqual(model.validated_counts,[None]*5+[1,0,2,None,None])
            model.event(dict(proof,nonce_v1_uint256_hex='d'*64,prime_count=True))
            self.assertEqual(model.validated_counts,[None]*10)

    def test_q_and_v_columns_align_and_accepted_has_no_blank_row(self):
        from rich.console import Console as RichConsole
        for engine in ('cpu','gpu'):
            base=ROOT/'cli'/('riecoin-'+engine)
            model=load(engine+'_alignment',base/'console.py').Console()
            model.emit=lambda *args,**kwargs:None
            model.rolling_seconds=60
            dashboard=load(engine+'_alignment_dashboard',base/'dashboard.py')
            for mode in ('pool','solo'):
                output=io.StringIO()
                metadata=dict(engine=engine.upper(),pool='example:2005',mining_mode=mode)
                if mode=='solo':metadata['mining_address']='ric1q'+'x'*38
                RichConsole(file=output,width=120,height=30,color_system=None).print(
                    dashboard.render(model,metadata,120,30,now=model.started))
                rows=output.getvalue().splitlines()
                self.assertEqual(len(rows),30)
                v=next(row for row in rows if 'V0 ' in row)
                q=next(row for row in rows if 'Q0 ' in row)
                for index in range(10):self.assertEqual(v.index('V'+str(index)+' '),q.index('Q'+str(index)+' '))
                accepted=next(i for i,row in enumerate(rows) if 'Accepted' in row)
                self.assertIn('Sent',rows[accepted+1])

    def test_late_jobs_and_multiple_sources_do_not_duplicate_proofs(self):
        for engine in ('cpu','gpu'):
            model=load(engine+'_late',ROOT/'cli'/('riecoin-'+engine)/'console.py').Console()
            model.emit=lambda *args,**kwargs:None
            model.proof_source_count=2
            for work in ('a','b'):
                model.event(dict(phase='work_dispatched',work_id=work))
            coverage=dict(phase='science_coverage',proof_classes_coverage=[False]*5+[True]*3,extension_coverage=True)
            model.event(dict(coverage,work_id='a',source_id=1))
            self.assertEqual(model.validated_counts,[None]*10)
            model.event(dict(coverage,work_id='b',source_id=2))
            self.assertEqual(model.validated_counts,[None]*5+[0]*5)
            self.assertEqual(model.extension_counts,[0,0])
            proof=dict(phase='tuple_proof_verified',work_id='a',template_id='same-template',
                       nonce_v1_uint256_hex='1'*64,prime_count=7,
                       proof_scope='individual_gmp32_tuple_not_stage_coverage',science_qualified=True,
                       science_scope='gmp64_extended_tuple_not_certificate',science_length=8)
            model.event(proof)
            for i in range(130):model.event(dict(phase='work_dispatched',work_id='later-'+str(i)))
            model.event(dict(phase='work_dispatched',work_id='a'))
            model.event(proof);model.event(dict(proof,work_id='b'))
            self.assertEqual(model.validated_counts,[None]*5+[0,0,1,1,0])
            self.assertEqual(model.extension_counts,[1,0])
            model.event(dict(proof,prime_count=6))
            self.assertTrue(model.validated_fault)
            self.assertEqual(model.validated_counts,[None]*10)
            model.close();self.assertIsNone(model.proof_db)

    def test_cpu_audit_classes_zero_through_four_are_real_not_funnel(self):
        model=load('cpu_low_classes',ROOT/'cli/riecoin-cpu/console.py').Console()
        model.emit=lambda *args,**kwargs:None
        model.event(dict(phase='work_dispatched',work_id='full'))
        model.event(dict(phase='science_coverage',work_id='full',proof_classes_coverage=[True]*8,extension_coverage=True))
        self.assertEqual(model.validated_counts,[0]*10)
        for i in range(5):
            model.event(dict(phase='tuple_proof_verified',work_id='full',template_id='full-t',nonce_v1_uint256_hex=format(i,'064x'),
                             prime_count=i,proof_scope='individual_gmp32_tuple_not_stage_coverage'))
        self.assertEqual(model.validated_counts,[1]*5+[0]*5)
        model.close()

    def test_real_solo_startup_and_thread_feedback_fit_120_by_30(self):
        from rich.console import Console as RichConsole
        for engine in ('cpu','gpu'):
            base=ROOT/'cli'/('riecoin-'+engine)
            model=load(engine+'_startup',base/'console.py').Console()
            model.change_threads=lambda *_:None
            model.thread_count=4;model.thread_capacity=8
            model.cpu_packages=[dict(device_id=1,package_id=0,eligible=True)] if engine=='cpu' else []
            model.thread_feedback='CPU 1: 4 threads'
            model.thread_feedback_until=model.started+100
            dashboard=load(engine+'_startup_dash',base/'dashboard.py')
            for observed in (0,10,59,60):
                model.rolling_seconds=observed
                output=io.StringIO()
                metadata=dict(engine=engine.upper(),mining_mode='solo',mining_address='ric1p'+'x'*58,pool='127.0.0.1:28333')
                RichConsole(file=output,width=120,height=30,color_system=None).print(dashboard.render(model,metadata,120,30,now=model.started+10))
                rendered=output.getvalue()
                self.assertNotIn('Enlarge the terminal',rendered)
                self.assertEqual(len(rendered.splitlines()),30)
                for label in ('Speed','Average','Accepted','Sent','V9','Q9','Stop safely'):
                    self.assertIn(label,rendered)
                if observed<60:self.assertIn('{:.0f} / 60 s'.format(observed),rendered)


if __name__=='__main__':unittest.main()
