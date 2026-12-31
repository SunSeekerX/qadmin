package com.qadmin.common;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertTrue;
import com.qadmin.config.AppProperties;
import com.qadmin.shared.JwtUtil;
import org.junit.jupiter.api.Test;

class AuthInterceptorAsyncTest {
  @Test void sessionWindowIsSignedAndNeverExceedsTheHardExpiry() {
    var props = new AppProperties();
    props.setJwtSecret("test-secret");
    var jwt = new JwtUtil(props);
    var payload = jwt.verify(jwt.sign(5, 3, "device", 8, props.getAdminSessionMaxPeriod()));
    assertEquals(604800L, payload.idle);
    assertEquals(2592000L, payload.exp - payload.sat);
    assertEquals(payload.iat, payload.sat);
    assertEquals(8, payload.tenantId);
    assertEquals(3, payload.pv);
    props.setTokenPeriod(120);
    props.setAdminSessionIdlePeriod(300);
    assertEquals(120L, props.getAdminSessionIdlePeriod());
    props.setAdminSessionMaxPeriod(30);
    assertEquals(60L, props.getAdminSessionIdlePeriod());
    assertTrue(props.getAdminSessionMaxPeriod() == 60);
    assertNull(jwt.verify(jwt.sign(5, 3, "device", 8, 0)));
  }

  @Test void startingAsyncResponseReleasesTheRequestThreadIdentity() {
    AuthHolder.set(new LoginUser());
    try {
      new AuthInterceptor(null, null, null).afterConcurrentHandlingStarted(null, null, null);
      assertNull(AuthHolder.get());
    } finally { AuthHolder.clear(); TenantContext.clear(); }
  }
}
