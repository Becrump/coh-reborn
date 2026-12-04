import unreal
from cpcommon import *  # noqa
refs = """1_CentralPark_Footprint_2gania7pfoeg2_UAID_387C764983945CDF02_1296577182 PCGVolume_UAID_387C7649839438DB02_2022633615 PCGVolume_UAID_387C7649839438DB02_2022637616 PCGVolume_UAID_387C7649839439DB02_1290570802 PCGVolume_UAID_387C76498394DCE702_1944600151 Spline_UAID_387C76498394C5DE02_1195736599 Spline_UAID_387C76498394C5DE02_1470179601 PCGVolume_UAID_387C7649839447DC02_1377087312 Spline_UAID_387C76498394B3DF02_1392886487 PCGVolume_UAID_387C7649839438DB02_2022641618 PCGVolume_UAID_387C7649839438DB02_2022646620 PCGVolume_UAID_387C7649839438DB02_2022648621 PCGVolume_UAID_387C76498394A5DF02_1886871024""".split()
byname = {a.get_name(): a for a in actors.get_all_level_actors()}
print("world", world().get_path_name(), "external?", list(byname.values())[0].is_package_external())
for r in refs:
    a = byname.get(r)
    print("%-75s %s" % (r, a.get_actor_label() if a else "** MISSING **"))
