import math
import unittest
from capture_csv import export_csv, measure, parse


class CaptureCsvTests(unittest.TestCase):
    def test_tsv_unit_conversion_and_exact_roundtrip(self):
        a=parse(b"time_ms\tCH1_mV\tCH2_V\n-1\t500\t\n0\t1000\t-2\n1\t1500\t\n","\t")
        self.assertEqual(a["time_s"],[-.001,0,.001])
        self.assertEqual(a["channels_V"],{"ch1":[.5,1,1.5],"ch2":[None,-2,None]})
        self.assertEqual(parse(export_csv(a))["channels_V"],a["channels_V"])
        b=measure(a)
        self.assertTrue(b["uniform_time"])
        self.assertEqual(b["channels"]["ch2"]["covered_duration_s"],0)
        self.assertIsNone(b["channels"]["ch2"]["rms_linear_on_known_intervals_V"])

    def test_linear_ramp_and_not_interpolating_across_absence(self):
        a=parse(b"t_s,x_V\n0,0\n1,1\n2,\n4,3\n5,4\n")
        b=measure(a)
        self.assertFalse(b["uniform_time"])
        row=b["channels"]["x"]
        self.assertEqual(row["covered_duration_s"],2)
        self.assertAlmostEqual(row["rms_linear_on_known_intervals_V"],math.sqrt(((1/3)+(37/3))/2))
        self.assertEqual(row["vpp_observed_V"],4)

    def test_tec_display_padding_warning_and_raw_empty(self):
        a=parse(b"# GW Instek GDS-1202B - Emulador\n# solver=own\ntime_s,ch1_V,math_V\n0,1,0\n1,2,0\n")
        self.assertTrue(a["tec_display_zeros_may_be_padding"])
        normalized=parse(export_csv(a))
        self.assertTrue(normalized["tec_display_zeros_may_be_padding"])
        self.assertEqual(normalized["comments"],a["comments"])
        b=parse(b"t_s,ch1_v,math_v\n0,1,\n1,2,\n")
        self.assertFalse(b["tec_display_zeros_may_be_padding"])
        self.assertEqual(measure(b)["channels"]["math"]["known_samples"],0)

    def test_legacy_screen_not_slx_math_source(self):
        from slx_capture import compare_capture
        data=("# Emulador Laboratorio TEC EL-2110 — Exportacion CSV Osciloscopio GDS-1202B\n"
              "# solver=mna, math_mode=0, earth_isolated=false\n"
              "time_s,ch1_V,ch2_V,math_V\n0,1,0,0\n1,2,0,0\n").encode("utf-8")
        a=parse(data)
        self.assertTrue(a["tec_display_zeros_may_be_padding"])
        s=measure(a)["channels"]
        self.assertEqual(s["math"]["known_samples"],0)
        self.assertEqual(s["math"]["quality_reason"],"math_disabled")
        self.assertIsNone(s["math"]["rms_samples_V"])
        self.assertEqual(s["ch2"]["known_samples"],2)
        self.assertFalse(s["ch2"]["measurement_eligible"])
        self.assertEqual(parse(export_csv(a,"\t"),"\t")["channels_V"],a["channels_V"])
        sim={"ok":True,"status":"simulated","sampleCount":2,"time":[0,1],"primarySignal":[0,0]}
        with self.assertRaisesRegex(ValueError,"display_padding_not_measurement"):
            compare_capture(sim,data,unit="V",channel="math")

    def test_display_math_units_and_mode(self):
        form=("# note\n# GW Instek GDS-1202B - Emulador Laboratorio TEC EL-2110\n"
              "# {meta}\ntime_s,ch1_V,ch2_V,math_V\n0,1,2,2\n1,3,4,12\n")
        for meta, reason in [("math_mode=3","math_product_requires_V2"),
                             ("math_mode=2, math_mode=1","math_mode_malformed"),
                             ("math_mode=9","math_mode_malformed"),
                             ("solver=mna","math_mode_unknown")]:
            with self.subTest(meta=meta):
                a=parse(form.format(meta=meta).encode())
                s=measure(a)["channels"]["math"]
                self.assertEqual(s["quality_reason"],reason)
                self.assertIsNone(s["vpp_observed_V"])
                self.assertIsNone(s["dc_sample_mean_V"])
                if reason=="math_mode_unknown":
                    self.assertTrue(parse(export_csv(a))["tec_display_zeros_may_be_padding"])
                else:
                    with self.assertRaisesRegex(ValueError,reason):
                        export_csv(a)
        a=parse(form.format(meta="math_mode=2").replace("0,1,2,2","0,1,2,3").replace("1,3,4,12","1,3,4,7").encode())
        s=measure(a)["channels"]["math"]
        self.assertEqual(s["vpp_observed_V"],4.0)
        self.assertFalse(s["measurement_eligible"])

    def test_real_zero_no_device_marker_and_utf8(self):
        data="# Medición sin procesar\ntime_s,math_V\n0,0\n1,0\n".encode()
        a=parse(data)
        self.assertFalse(a["tec_display_zeros_may_be_padding"])
        self.assertEqual(measure(a)["channels"]["math"]["known_samples"],2)
        self.assertEqual(parse(export_csv(a))["comments"],a["comments"])

    def test_product_capture_has_its_own_dimension(self):
        for suffix in ("V2", "V²", "V^2"):
            data=("# GW Instek GDS-1202B - Emulador\n# math_mode=3, missing=blank\n"
                  f"time_s,ch1_V,ch2_V,math_{suffix}\n0,1,2,2\n1,0,2,0\n2,3,,\n3,3,4,12\n").encode()
            p=parse(data)
            self.assertFalse(p["tec_display_zeros_may_be_padding"])
            self.assertNotIn("math",p["channels_V"])
            self.assertEqual(p["channels_V2"]["math"],[2,0,None,12])
            row=measure(p)["channels"]["math"]
            self.assertEqual(row["unit"],"V²")
            self.assertEqual(row["known_samples"],3)
            self.assertNotIn("vpp_observed_V",row)
            self.assertEqual(row["vpp_observed_V2"],12)
            self.assertAlmostEqual(row["rms_samples_V2"],math.sqrt(148/3))
            self.assertEqual(row["covered_duration_s"],1)
            normalized=export_csv(p,"\t")
            self.assertIn(b"math_V2",normalized)
            restored=parse(normalized,"\t")
            self.assertEqual(restored["channels_V"],p["channels_V"])
            self.assertEqual(restored["channels_V2"],p["channels_V2"])
        bad=parse(data.replace(b"math_mode=3",b"math_mode=1"))
        self.assertEqual(measure(bad)["channels"]["math"]["known_samples"],0)
        with self.assertRaisesRegex(ValueError,"math_voltage_requires_V"):
            export_csv(bad)

    def test_explicit_missing_not_numeric_zero(self):
        data=(b"# GW Instek GDS-1202B - Emulador\n# math_mode=0, missing=blank\n"
              b"time_s,ch1_V,ch2_V,math_V\n0,0,,\n1,1,,\n")
        row=measure(parse(data))["channels"]
        self.assertEqual(row["ch1"]["known_samples"],2)
        self.assertEqual(row["ch2"]["known_samples"],0)
        self.assertEqual(row["math"]["quality_reason"],"math_disabled")
        self.assertIsNone(row["math"]["rms_samples_V"])

    def test_slx_voltage_does_not_accept_power_of_voltage_or_disabled_math(self):
        from slx_capture import compare_capture
        sim={"ok":True,"status":"simulated","sampleCount":2,"time":[0,1],"primarySignal":[0,0]}
        data=(b"# GW Instek GDS-1202B - Emulador\n# math_mode=0, missing=blank\n"
              b"time_s,ch1_V,math_V\n0,1,0\n1,2,0\n")
        with self.assertRaisesRegex(ValueError,"math_disabled"):
            compare_capture(sim,data,unit="V",channel="math")
        product=data.replace(b"math_mode=0",b"math_mode=3").replace(b"math_V",b"math_V2")
        with self.assertRaisesRegex(ValueError,"capture_unit_mismatch"):
            compare_capture(sim,product,unit="V",channel="math")
        self.assertIsNotNone(compare_capture(sim,data.replace(b"math_mode=0",b"math_mode=1"),
                                             unit="V",channel="math"))

    def test_invalid_inputs_fail(self):
        for a in (
            b"time,x_V\n0,1\n1,2",
            b"t_s,x_V,x_mV\n0,1,1\n1,2,2",
            b"t_s,x_V\n1,0\n1,1",
            b"t_s,x_V\n0,NaN\n1,2",
            b"t_s,x_V\n0,0,2\n1,100000",
            b"t_s,x_V\n0,=1+2\n1,4"):
            with self.subTest(a=a), self.assertRaises(ValueError):
                parse(a)
