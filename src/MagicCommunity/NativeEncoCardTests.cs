using System.Text.Json;
namespace MagicCommunity;
internal static class NativeEncoCardTests
{
    internal static void Run(Action<string,bool> check)
    {
        static JsonElement J(string text)=>JsonDocument.Parse(text).RootElement.Clone();
        var state=CompositionEncoDeckCardData.Normalize(J("""
            {"available":true,"deviceConnected":true,"controlReady":true,"canSetNoise":true,
             "deviceName":"HUAWEI FreeBuds Pro 2","noiseMode":"Off","noiseStale":false,
             "modes":[{"mode":"Off","label":"关闭","index":7},{"mode":"NoiseCancellation","label":"降噪","index":2,"enabled":false}],
             "levels":[{"index":9,"label":"深度","selected":true},{"index":3,"label":"轻度","enabled":false}]}
            """));
        check("Enco mode preserves explicit provider index",state.GetProperty("modes")[0].GetProperty("index").GetInt32()==7);
        check("Enco omitted capability flag defaults to current ready state",state.GetProperty("modes")[0].GetProperty("enabled").GetBoolean());
        check("Enco disabled capability survives normalization",!state.GetProperty("modes")[1].GetProperty("enabled").GetBoolean()&&!state.GetProperty("levels")[1].GetProperty("enabled").GetBoolean());
        check("Enco dispatch uses declared index rather than array slot",CompositionEncoDeckCardData.Allowed(state,"setNoiseMode",7)&&!CompositionEncoDeckCardData.Allowed(state,"setNoiseMode",0));
        check("Enco dispatch refuses disabled choices",!CompositionEncoDeckCardData.Allowed(state,"setNoiseMode",2)&&!CompositionEncoDeckCardData.Allowed(state,"setNoiseOption",3));
        check("Enco noncontiguous strength index remains actionable",CompositionEncoDeckCardData.Allowed(state,"setNoiseOption",9));
        bool duplicate=false;try{CompositionEncoDeckCardData.Normalize(J("""{"modes":[{"mode":"Off","index":1},{"mode":"Adaptive","index":1}]}"""));}catch(System.IO.InvalidDataException){duplicate=true;}
        check("Enco duplicate provider indices are refused",duplicate);
        var old=CompositionEncoDeckCardData.Normalize(J("""{"available":true,"deviceConnected":true,"controlReady":true,"canSetNoise":true,"modes":[{"mode":"Off"},{"mode":"Adaptive"}]}"""));
        check("Enco older provider keeps array ordinal compatibility",CompositionEncoDeckCardData.Allowed(old,"setNoiseMode",1));
        var audio=J("""{"available":true,"defaultDeviceId":"owned-output","defaultDeviceName":"耳机 (HUAWEI FreeBuds Pro 2)","volume":0.68,"muted":false,"devices":[{"id":"owned-output","name":"耳机 (HUAWEI FreeBuds Pro 2)"},{"id":"speakers","name":"扬声器 Realtek"}]}""");
        check("Enco audio uniquely matches current headphone endpoint",NativeSystemUiSession.EncoAudioTarget(state,audio)=="owned-output");
        var speakers=J("""{"available":true,"defaultDeviceId":"speakers","defaultDeviceName":"扬声器 Realtek","devices":[{"id":"owned-output","name":"HUAWEI FreeBuds Pro 2"},{"id":"speakers","name":"扬声器 Realtek"}]}""");
        check("Enco volume does not bind unrelated default speakers",NativeSystemUiSession.EncoAudioTarget(state,speakers)=="");
        var ambiguous=J("""{"available":true,"defaultDeviceId":"a","defaultDeviceName":"HUAWEI FreeBuds Pro 2","devices":[{"id":"a","name":"HUAWEI FreeBuds Pro 2"},{"id":"b","name":"HUAWEI FreeBuds Pro 2"}]}""");
        check("Enco duplicate headphone names disable audio controls",NativeSystemUiSession.EncoAudioTarget(state,ambiguous)=="");
        check("Enco missing state disables audio controls",NativeSystemUiSession.EncoAudioTarget(default,audio)=="");
    }
}
