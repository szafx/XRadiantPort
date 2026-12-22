#!/bin/sh
set -eu

host="$(dirname "$0")/../xradiant/XRQjsHost.c"
eng="$(dirname "$0")/../xradiant/XRJSEngine.m"
port="$(dirname "$0")/../xradiant/XRPort.m"
panel="$(dirname "$0")/../xradiant/XRConfigPanel.m"

echo "[1/5] XRQjsHost.c exposes the full XRadiant JS API surface..."
for sym in requestString requestStringNew requestStringAll requestStringAllNew requestStringAllList \
           TaskRecord getTodays hasIntervalHours hasMonth hasWeek hasEvery12Hours hasEvery3Hours \
           BaseHook baseHook getBoolean getUserAction getFriendName \
           Statistics RuntimeInfo Extensions TeamOperationCache NotificationUtil \
           Mtop __requestStructured Http HttpSettings BaseTaskRpcCall \
           SystemTimer DateUtil UrlUtils RandomUtil Base64 md5Encode uuid sleep getServerTime \
           safeImport safeRun; do
  grep -Fq "$sym" "$host" || { echo "missing: $sym"; exit 1; }
done

echo "[2/5] module loader + preludes present..."
grep -Fq "JS_SetModuleLoaderFunc" "$host"
grep -Fq "xr_module_loader" "$host"
grep -Fq "modulePromises" "$host"
grep -Fq "Mtop.requestData" "$host"

echo "[3/5] engine wires H5 rpc / mtop / config / kv callbacks..."
grep -Fq "xrhost_rpc" "$eng"
grep -Fq "performMtopApi" "$eng"
grep -Fq "actionValueForId" "$eng"
grep -Fq "runAntOrchardWithCompletion" "$eng"
grep -Fq "kXRScript_AntOrchard" "$eng"

echo "[4/5] port + settings panel wired..."
grep -Fq "XRPortRunCloudFarmScriptIfNeeded" "$port"
grep -Fq "XRPortRunNow" "$port"
grep -Fq "施肥次数" "$panel"
grep -Fq "syncFromCloud" "$panel"
grep -Fq "reloginFromCloud" "$panel"
grep -Fq "proactiveRefreshIfDueWithCompletion" "$port"

echo "[5/5] cloud protocol client + crypto present..."
cloud="$(dirname "$0")/../xradiant/XRCloudClient.m"
for sym in "xr_cloud_xwing_encaps" "xr_hkdf_sha256_32" "xr_aes256gcm_decrypt" "xr_xchacha20poly1305_decrypt" \
           "/app/user/check" "/app/session/keyExchange" "/app/user/refresh" "/app/v2/task/script/payload" \
           "XRADIANT-REQUEST-V2" "XRADIANT-RESPONSE-V2" "XRADIANT-SCRIPT-AAD-V1" "XRADIANT-KEY-EXCHANGE-V3"; do
  grep -Fq "$sym" "$cloud" || { echo "missing in XRCloudClient.m: $sym"; exit 1; }
done
ls "$(dirname "$0")/../xradiant/crypto/fips202.c" >/dev/null
ls "$(dirname "$0")/../xradiant/crypto/mlkem768/kem.c" >/dev/null
ls "$(dirname "$0")/../xradiant/crypto/curve25519-donna.c" >/dev/null

echo "✅ XR runtime structural checks passed."
