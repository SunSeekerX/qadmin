data "external_schema" "gorm" {
  program = [
    "go",
    "run",
    "-mod=mod",
    "./cmd/atlas_loader",
  ]
}

env "dev" {
  src = data.external_schema.gorm.url
  url = getenv("ATLAS_URL")
  dev = "docker://mysql/8/dev"
}

diff {
  skip {
    drop_table = true
  }
}
