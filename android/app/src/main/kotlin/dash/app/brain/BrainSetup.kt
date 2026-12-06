package dash.app.brain

import dash.app.Settings
import dash.core.BrainChain
import dash.core.BrainKind
import dash.core.BrainRules
import dash.core.BrainSource
import dash.core.Gateway
import dash.core.HomeTools
import dash.core.Http
import dash.core.ModTools
import dash.core.ReportStore
import dash.core.TruckTools
import dash.core.Truckd

/** The truck brain from the app's settings: home, this phone, then the cloud if allowed. */
object BrainSetup {
    fun chain(s: Settings, modelHttp: Http, truckdHttp: Http, reports: ReportStore): BrainChain {
        val rules = BrainRules(cloudOn = s.cloudOn, cloudSeesPosition = s.cloudSeesPosition)
        val sources = listOf(
            BrainSource(BrainKind.HOME, s.homeBrainUrl, s.homeBrainKey, s.homeBrainModel),
            BrainSource(BrainKind.PHONE, s.brainUrl, s.brainKey, s.brainModel),
            BrainSource(BrainKind.CLOUD, if (s.cloudUrl.trim().startsWith("https://")) s.cloudUrl else "", s.cloudKey, s.cloudModel),
        )
        val truckd = if (s.truckdHost.isNotBlank() && s.ownerToken.isNotBlank()) Truckd(s.truckdHost, s.ownerToken, truckdHttp) else null
        // Calling home (Omi, T.I.T.A.N, FAITH) goes only through your own https gateway.
        val home = if (s.gatewayUrl.trim().startsWith("https://") && s.gatewayToken.isNotBlank()) Gateway(s.gatewayUrl, s.gatewayToken, truckdHttp) else null
        return BrainChain(sources, rules, modelHttp, { kind ->
            val all = TruckTools.all({ reports.state.value }, s.units, truckd?.let { t -> { t.fobStatus() } }) + ModTools.heard({ reports.state.value }) +
                (home?.let { HomeTools.all(it) } ?: emptyList())
            BrainChain.toolsFor(kind, all, rules)
        })
    }
}
