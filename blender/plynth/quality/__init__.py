from collections import namedtuple

MAX_FINDINGS = 50
STATUSES = ("pass", "warning", "fail", "skipped")
# The status a check gets when it raises instead of answering: shown, never blocking.
ERROR = "error"

# What each quality check module registers: where it runs in the order, the phase ("scene" or "file"), the
# name shown to the user, a function run(ctx) that returns the dictionary made by result(), and the ids of the
# export profiles (exporting/profiles/) it is limited to. A check that names none runs for every profile, so a
# new profile needs no change to the checks.
QualityCheck = namedtuple("QualityCheck", "order phase name run profiles", defaults=(None,))

UNREAL = "unreal"


# Says whether a check runs for the export profile: every profile when it names none, else only those it names.
def applies(check, profile_id):
    return not check.profiles or profile_id in check.profiles


# Makes one finding. The object is the exported object or slot it is about, the plan id is what the app can
# select. Either can be None.
def finding(message, obj=None, plan_id=None):
    return {"object": obj, "plan_id": plan_id, "message": message}


# Makes the answer of a check: status, one plain sentence and the findings. At most 50 findings are kept and
# the message then says how many there were.
def result(status, message, findings=None):
    findings = list(findings or [])
    if len(findings) > MAX_FINDINGS:
        message = "%s (%d findings, the first %d are listed.)" % (message, len(findings), MAX_FINDINGS)
        findings = findings[:MAX_FINDINGS]
    return {"status": status, "message": message, "findings": findings}
