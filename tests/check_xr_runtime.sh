#!/bin/sh
set -eu

host="$(dirname "$0")/../xradiant/XRQjsHost.c"
eng="$(dirname "$0")/../xradiant/XRJSEngine.m"
port="$(dirname "$0")/../xradiant/XRPort.m"
panel="$(dirname "$0")/../xradiant/XRConfigPanel.m"

echo "[1/4] XRQjsHost.c exposes the full XRadiant JS API surface..."
for sym in requestString requestStringNew requestStringAll requestStringAllNew requestStringAllList \
           TaskRecord getTodays hasIntervalHours hasMonth hasWeek hasEvery12Hours hasEvery3Hours \
           BaseHook baseHook getBoolean getUserAction getFriendName \
           Statistics RuntimeInfo Extensions TeamOperationCache NotificationUtil \
           Mtop __requestStructured Http HttpSettings BaseTaskRpcCall \
           SystemTimer DateUtil UrlUtils RandomUtil Base64 md5Encode uuid sleep getServerTime \
           safeImport safeRun; do
  grep -Fq "$sym" "$host" || { echo "missing: $sym"; exit 1; }
done

echo "[2/4] module loader + preludes present..."
grep -Fq "JS_SetModuleLoaderFunc" "$host"
grep -Fq "xr_module_loader" "$host"
grep -Fq "modulePromises" "$host"
grep -Fq "Mtop.requestData" "$host"

echo "[3/4] engine wires H5 rpc / mtop / config / kv callbacks..."
grep -Fq "xrhost_rpc" "$eng"
grep -Fq "performMtopApi" "$eng"
grep -Fq "actionValueForId" "$eng"
grep -Fq "runAntOrchardWithCompletion" "$eng"
grep -Fq "kXRScript_AntOrchard" "$eng"

echo "[4/4] port + settings panel wired..."
grep -Fq "XRPortRunCloudFarmScriptIfNeeded" "$port"
grep -Fq "XRPortRunNow" "$port"
grep -Fq "施肥次数" "$panel"

echo "✅ XR runtime structural checks passed."
