import { Module, Global } from '@nestjs/common'
import { TypeOrmModule } from '@nestjs/typeorm'

import { AbstractProxyPoolService, AbstractTlsFingerprintService } from 'src/modules_biz_shared/proxy_pool'
import * as entities from './proxy.entities'
import { ProxyPoolService } from './proxy_pool.service'
import { ProxyHealthService } from './proxy_health.service'
import { ProxyStatsChService } from './proxy_stats_ch.service'
import { TlsFingerprintService } from './tls_fingerprint.service'
import { ProxyStressService } from './proxy_stress.service'
import { ProxyPoolController } from './proxy_pool.controller'

@Global()
@Module({
  imports: [TypeOrmModule.forFeature([entities.ProxyPool, entities.ProxyGroup, entities.ProxyGroupRel, entities.ProxyConfig, entities.TlsFingerprintProfile])],
  controllers: [ProxyPoolController],
  providers: [
    ProxyPoolService,
    ProxyHealthService,
    ProxyStatsChService,
    TlsFingerprintService,
    ProxyStressService,
    { provide: AbstractProxyPoolService, useExisting: ProxyPoolService },
    { provide: AbstractTlsFingerprintService, useExisting: TlsFingerprintService },
  ],
  exports: [
    ProxyPoolService,
    ProxyHealthService,
    ProxyStatsChService,
    TlsFingerprintService,
    ProxyStressService,
    AbstractProxyPoolService,
    AbstractTlsFingerprintService,
  ],
})
export class ProxyPoolModule {}
