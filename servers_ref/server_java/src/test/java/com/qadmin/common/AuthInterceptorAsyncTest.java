package com.qadmin.common;

import static org.junit.jupiter.api.Assertions.assertNull;
import org.junit.jupiter.api.Test;

class AuthInterceptorAsyncTest {
  @Test void startingAsyncResponseReleasesTheRequestThreadIdentity() {
    AuthHolder.set(new LoginUser());
    try {
      new AuthInterceptor(null, null, null).afterConcurrentHandlingStarted(null, null, null);
      assertNull(AuthHolder.get());
    } finally { AuthHolder.clear(); TenantContext.clear(); }
  }
}
