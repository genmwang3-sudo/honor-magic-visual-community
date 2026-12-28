param([Parameter(Mandatory)][string]$OutputDirectory)
$ErrorActionPreference='Stop'
$repo=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../..'))
. (Join-Path $repo 'tools/workspace/Workspace.ps1')
$context=Get-MagicWorkspaceContext $repo
$null=Set-MagicWorkspaceEnvironment $context
$out=[IO.Path]::GetFullPath($OutputDirectory)
if(-not(Test-MagicWorkspaceOutput -CheckoutRoot $repo -OutputDirectory $out)){throw 'Use a real output inside the interconnect line build area.'}
if(Test-Path -LiteralPath $out){throw 'Use a new output directory.'}
[void][IO.Directory]::CreateDirectory($out)
$phone=Join-Path $repo 'integrations/interconnect-topdrop/phone/android'
$tests=Join-Path $repo 'integrations/interconnect-topdrop/tests/peer-trust'
$source=[IO.File]::ReadAllText((Join-Path $phone 'SyncEngine.java'))
$begin=$source.IndexOf('    static String bindingId(JSONObject pair)')
$end=$source.IndexOf('    private void publish()', $begin)
if($begin -lt 0 -or $end -lt 0){throw 'Actual binding methods could not be extracted.'}
$methods=$source.Substring($begin,$end-$begin)
$pinned=[IO.File]::ReadAllText((Join-Path $phone 'PinnedClient.java'))
$begin=$pinned.IndexOf('    public static String hex(byte[] bytes)')
$end=$pinned.IndexOf('    public static void validateEndpoint', $begin)
if($begin -lt 0 -or $end -lt 0){throw 'Actual hex helper could not be extracted.'}
$hex=$pinned.Substring($begin,$end-$begin)
$storeSource=[IO.File]::ReadAllText((Join-Path $phone 'PrivateStore.java'))
$storeBegin=$storeSource.IndexOf('    void savePair(JSONObject pair)')
$storeEnd=$storeSource.IndexOf('    private void savePairRaw(',$storeBegin)
if($storeBegin -lt 0 -or $storeEnd -lt 0){throw 'Actual store methods could not be extracted.'}
$storeMethods=$storeSource.Substring($storeBegin,$storeEnd-$storeBegin)
$header=@'
package lab.magiccalendar;
import java.security.MessageDigest;
import java.nio.charset.StandardCharsets;
final class TargetMethods {
    static final class JSONObject {
        private static int sequence;
        private static final java.util.Map<String,java.util.Map<String,Object>> snapshots=new java.util.HashMap<>();
        private final java.util.Map<String,Object> values=new java.util.HashMap<>();
        JSONObject(){}
        JSONObject(String snapshot){values.putAll(snapshots.get(snapshot));}
        JSONObject put(String key,Object value){values.put(key,value);return this;}
        String optString(String key){Object v=values.get(key);return v==null?"":String.valueOf(v);}
        String getString(String key){if(!values.containsKey(key))throw new IllegalStateException(key);return optString(key);}
        long optLong(String key,long fallback){Object v=values.get(key);return v instanceof Number?((Number)v).longValue():fallback;}
        boolean optBoolean(String key,boolean fallback){Object v=values.get(key);return v instanceof Boolean?(Boolean)v:fallback;}
        boolean has(String key){return values.containsKey(key);}
        public String toString(){String key="fixture-"+(++sequence);snapshots.put(key,new java.util.HashMap<>(values));return key;}
    }
    private static final Object PAIR_LOCK=new Object();
    private JSONObject raw;
    void seedRaw(JSONObject value){raw=new JSONObject(value.toString());}
    JSONObject rawFixture(){return raw==null?null:new JSONObject(raw.toString());}
    private JSONObject loadPairRaw(){return rawFixture();}
    private void savePairRaw(JSONObject value){raw=new JSONObject(value.toString());}
    static final class SyncEngine {
        static String bindingId(JSONObject value){return TargetMethods.bindingId(value);}
    }
    static final class PinnedClient {
'@
$nl=[Environment]::NewLine
$generated=$header+$nl+$hex+$nl+'    }'+$nl+$methods+$nl+$storeMethods+$nl+'}'+$nl
$extracted=Join-Path $out 'TargetMethods.java';[IO.File]::WriteAllText($extracted,$generated,[Text.UTF8Encoding]::new($false))

$certKey=[Security.Cryptography.RSA]::Create(2048)
$request=[Security.Cryptography.X509Certificates.CertificateRequest]::new('CN=OwnedPeerTrustFixture',$certKey,[Security.Cryptography.HashAlgorithmName]::SHA256,[Security.Cryptography.RSASignaturePadding]::Pkcs1)
$cert=$request.CreateSelfSigned([DateTimeOffset]::UtcNow.AddMinutes(-5),[DateTimeOffset]::UtcNow.AddDays(1))
$pfx=Join-Path $out 'owned-fixture.p12'
[IO.File]::WriteAllBytes($pfx,$cert.Export([Security.Cryptography.X509Certificates.X509ContentType]::Pfx,'fixture-only'))
$cert.Dispose();$certKey.Dispose()
$module=Join-Path $repo 'integrations/interconnect-topdrop/receiver/peer-identity.mjs'
$proofScript=@'
import {pathToFileURL} from 'node:url';
const {signProof}=await import(pathToFileURL(process.argv[1]).href);
console.log(signProof('01'.repeat(32),'02'.repeat(32),'03'.repeat(32),'00000000-0000-0000-0000-000000000001','https://192.168.1.8:18451'));
'@
$vector=& (Join-Path $context.Tools 'node/node.exe') --input-type=module -e $proofScript $module
if($LASTEXITCODE -ne 0 -or "$vector" -notmatch '^[0-9a-f]{64}$'){throw 'Node proof vector failed.'}
$classes=Join-Path $out 'classes';[void][IO.Directory]::CreateDirectory($classes)
$java=Join-Path $context.Tools 'jdk/bin/java.exe';$javac=Join-Path $context.Tools 'jdk/bin/javac.exe'
& $javac --release 17 -encoding UTF-8 -d $classes (Join-Path $phone 'PeerTrust.java') (Join-Path $tests 'PeerTrustChecks.java') (Join-Path $tests 'TargetBindingChecks.java') $extracted *> (Join-Path $out 'javac.log')
if($LASTEXITCODE){throw 'Peer trust component compile failed; inspect javac.log.'}
& $java -cp $classes lab.magiccalendar.PeerTrustChecks $pfx "$vector" *> (Join-Path $out 'trust-checks.json')
if($LASTEXITCODE){throw 'Peer trust/TLS component checks failed; inspect trust-checks.json.'}
& $java -cp $classes lab.magiccalendar.TargetBindingChecks *> (Join-Path $out 'binding-checks.json')
if($LASTEXITCODE){throw 'Extracted target-binding checks failed; inspect binding-checks.json.'}
& (Join-Path $PSScriptRoot 'check-android-source.ps1') -Sdk (Join-Path $context.Tools 'android-sdk') -JavaHome (Join-Path $context.Tools 'jdk') *> (Join-Path $out 'android-analysis.log')
if($LASTEXITCODE){throw 'Android source analysis failed.'}
$trust=Get-Content -LiteralPath (Join-Path $out 'trust-checks.json') -Raw|ConvertFrom-Json
$bindings=Get-Content -LiteralPath (Join-Path $out 'binding-checks.json') -Raw|ConvertFrom-Json
$files=@('integrations/interconnect-topdrop/phone/android/PeerTrust.java','integrations/interconnect-topdrop/phone/android/TrustedPeerDiscovery.java','integrations/interconnect-topdrop/phone/android/PinnedClient.java','integrations/interconnect-topdrop/phone/android/PrivateStore.java','integrations/interconnect-topdrop/phone/android/SyncEngine.java','integrations/interconnect-topdrop/receiver/peer-identity.mjs','integrations/interconnect-topdrop/tests/peer-trust/PeerTrustChecks.java','integrations/interconnect-topdrop/tests/peer-trust/TargetBindingChecks.java','integrations/interconnect-topdrop/tools/check-peer-trust.ps1')
$receipt=[ordered]@{allPass=($trust.allPass -and $bindings.allPass);trust=$trust;binding=$bindings;count=($trust.count+$bindings.count);scope='Pure production trust logic, real owned loopback TLS, fake discovery budget and extracted actual binding methods; Android parse/analyze only';actualNsdCalled=$false;deviceAccessed=$false;apkBuilt=$false;productBuilt=$false;extractedMethodsSha256=(Get-FileHash -LiteralPath $extracted).Hash;sources=@($files|ForEach-Object{@{path=$_;sha256=(Get-FileHash -LiteralPath (Join-Path $repo $_)).Hash}})}
$receipt|ConvertTo-Json -Depth 6|Set-Content -LiteralPath (Join-Path $out 'receipt.json') -Encoding utf8
[pscustomobject]$receipt|Select-Object allPass,count,actualNsdCalled,apkBuilt|ConvertTo-Json -Compress
