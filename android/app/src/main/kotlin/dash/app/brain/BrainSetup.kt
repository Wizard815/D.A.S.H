package dash.app.brain

import dash.app.Settings
import dash.core.BrainChain
import dash.core.BrainKind
import dash.core.BrainRules
import dash.core.BrainSource
import dash.core.FaithHttp
import dash.core.Gateway
import dash.core.HomeTools
import dash.core.Http
import dash.core.ModHomeLink
import dash.core.ModTools
import dash.core.OmiHttp
import dash.core.ReportStore
import dash.core.TitanHttp
import dash.core.TruckTools
import dash.core.Truckd
import dash.core.UrlConnectionHttp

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
        // Calling home (Omi, T.I.T.A.N, FAITH): the mods first, your own https gateway when they don't answer.
        val homeHttp = UrlConnectionHttp(connectMs = 2500, readMs = 65_000)
        val gateway = if (s.gatewayUrl.trim().startsWith("https://") && s.gatewayToken.isNotBlank()) Gateway(s.gatewayUrl, s.gatewayToken, homeHttp) else null
        val omi = if (s.omiUrl.isNotBlank() && s.omiKey.trim().startsWith("omi_dev_")) OmiHttp(s.omiUrl, s.omiKey.trim(), homeHttp) else null
        val titan = if (s.titanUrl.isNotBlank() && s.titanToken.isNotBlank()) TitanHttp(s.titanUrl, s.titanToken, truckdHttp) else null
        val faith = if (s.faithUrl.isNotBlank() && s.faithToken.trim().startsWith("fapp_")) FaithHttp(s.faithUrl, s.faithToken.trim(), homeHttp) else null
        val home = ModHomeLink.of(omi, titan, faith, gateway)
        return BrainChain(sources, rules, modelHttp, { kind ->
            val all = TruckTools.all({ reports.state.value }, s.units, truckd?.let { t -> { t.fobStatus() } }) + ModTools.heard({ reports.state.value }) +
                (home?.let { HomeTools.all(it) } ?: emptyList())
            BrainChain.toolsFor(kind, all, rules)
        })
    }
}
