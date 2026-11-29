from pydantic_settings import BaseSettings, SettingsConfigDict


class Settings(BaseSettings):
    app_name: str = "Currency Forecast AI"
    database_url: str = "postgresql+psycopg://postgres:postgres@localhost:5432/currency"
    cors_origins: list[str] = ["http://localhost:5173"]
    embedding_dim: int = 1536

    model_config = SettingsConfigDict(env_file=".env")


settings = Settings()